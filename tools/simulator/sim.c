/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * Simulator: one application run on the build machine by the firmware's own
 * interpreter, host API, kit and window manager. The panel is a frame in memory;
 * buttons and screen are the device's development API (/api/dev) on localhost;
 * the store and the files are folders. The network is the starting program's,
 * asked one request per line on --fetcher-port, so no HTTP library is linked;
 * answers can be replaced by mocks.
 *
 *     perinkpheral-sim --apps <folder> --app <name> --state <folder>
 *                      [--port 8401] [--port-file <file>] [--language en]
 *                      [--font departure|jersey]
 *                      [--glyphs <folder>] [--mocks <file.json>] [--clock]
 *                      [--at <unix time>] [--fetcher-port <port>]
 *
 * <apps>/<name> holds the application as tools/perinkpheral builds it: app.wasm,
 * manifest.json and its files. <state> keeps what the application stores.
 *
 * Beyond the device's API, /api/sim: background and foreground (the application
 * leaves the screen and is loaded only for what comes to it),
 * intent?kind=started|time_changed|network_up, alarm?id=N (fires now),
 * forward?seconds=N (the clock and every deadline advance).
 *
 * --at starts the clock at the given moment and lets it run, for reproducible screens.
 */
#include <stdatomic.h>
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "app.h"
#include "app_delivery.h"
#include "answer_headers.h"
#include "app_manifest.h"
#include "poll_schedule.h"
#include "poll_cooldown.h"
#include "poll_round.h"
#include "app_scene.h"
#include "app_store.h"
#include "app_space.h"
#include "deadline_table.h"
#include "gfx.h"
#include "gfx_icons.h"
#include "host_api.h"
#include "json_pick.h"
#include "json_tree.h"
#include "notice.h"
#include "notifications.h"
#include "low_battery.h"
#include "scene.h"
#include "signal_bars.h"
#include "appconf.h"
#include "header.h"
#include "question_press.h"
#include "back_switch.h"
#include "scenes.h"
#include "screens.h"
#include "text_template.h"
#include "poller_tcp.h"
#include "units.h"
#include "wm.h"
#include "words.h"

#define SCREEN_WIDTH  400
#define SCREEN_HEIGHT 300
#define FRAME_BYTES   (SCREEN_WIDTH / BITS_PER_BYTE * SCREEN_HEIGHT)

#define LOG_KEPT_BYTES    (256 * 1024)
#define REQUEST_HEAD_MAX  8192
#define REQUEST_BODY_MAX  (2 * 1024 * 1024)
#define PATH_BYTES        PATH_MAX /* what realpath() writes: 1024 on macOS, 4096 on Linux */
#define FIRST_POLLS_MS    2000     /* after a start, as the device spreads them */
#define REDIRECTS_MAX     3
#define REQUEST_TIMEOUT_S 15
#define WAIT_MAX_MS       1000

typedef enum { DUE_TIMER, DUE_ALARM, DUE_POLL, DUE_MINUTE, DUE_START, DUE_NOTICE } due_kind_t;

/* ---- options ---- */

static struct {
    const char *apps;
    const char *app;
    const char *state;
    const char *language;
    const char *glyphs;
    const char *mocks;
    int         fetcher_port; /* the network of the program that started the simulator, on this port */
    int         port;         /* 0: one the system picks, said in the log and in --port-file */
    const char *port_file;
    bool        jersey;
    bool        clock;
    int64_t     at; /* where the clock starts; 0: the computer's */
} s_options = { .language = "en", .port = 8401 };

/* ---- time ---- */

static atomic_int_fast64_t s_forward_ms;
static int64_t             s_started_ms;
static uint32_t            s_boot_id;

static int64_t monotonic_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * MS_PER_SECOND + now.tv_nsec / 1000000 + s_forward_ms;
}

static atomic_int_fast64_t s_clock_offset_s;

static int64_t unix_now(void)
{
    return (int64_t)time(NULL) + atomic_load(&s_clock_offset_s) + s_forward_ms / MS_PER_SECOND;
}

/* ---- log: main thread only; served by /api/log and the console ---- */

static char    *s_log;
static size_t   s_log_length;
static uint64_t s_log_written; /* every byte ever written: where an answer ended */

static void log_text(const char *text, size_t length)
{
    fwrite(text, 1, length, stdout);
    fflush(stdout);
    if (length > LOG_KEPT_BYTES) {
        text += length - LOG_KEPT_BYTES;
        length = LOG_KEPT_BYTES;
    }
    if (s_log_length + length > LOG_KEPT_BYTES) {
        size_t dropped = s_log_length + length - LOG_KEPT_BYTES;
        memmove(s_log, s_log + dropped, s_log_length - dropped);
        s_log_length -= dropped;
    }
    memcpy(s_log + s_log_length, text, length);
    s_log_length += length;
    s_log_written += length;
}

static void log_line(char level, const char *tag, const char *format, ...)
{
    char line[1024];
    int  at = snprintf(line, sizeof line, "%c (%lld) %s: ", level, (long long)(monotonic_ms() - s_started_ms),
                       tag);
    va_list arguments;
    va_start(arguments, format);
    at += vsnprintf(line + at, sizeof line - (size_t)at, format, arguments);
    va_end(arguments);
    if (at > (int)sizeof line - 2) {
        at = (int)sizeof line - 2;
    }
    line[at++] = '\n';
    log_text(line, (size_t)at);
}

/* ---- application ---- */

static app_manifest_t       s_manifest;
static char                *s_manifest_json;
static scene_t             *s_app_scene;
static app_delivery_state_t s_delivery;
static wm_t                 s_wm;
static deadline_table_t     s_deadlines;
static uint32_t             s_poll_every_s[APP_POLLS_MAX];
static uint32_t             s_poll_override_s[APP_POLLS_MAX];
static poll_schedule_t      s_poll_schedule;
static poll_rounds_t        s_poll_rounds;
static int64_t              s_poll_cooldown_until_ms;
static int64_t              s_poll_run_accepted_ms;
static bool                 s_last_job_was_request;
static uint32_t             s_network_generation;
static int32_t              s_alarm_every_s[HOST_ALARM_COUNT];
static int64_t              s_alarm_at[HOST_ALARM_COUNT];
static int64_t              s_alarm_due_uptime_ms[HOST_ALARM_COUNT];
static bool                 s_time_changed;
static uint8_t              s_bits[FRAME_BYTES];
static gfx_t                s_screen;
static uint32_t             s_frames;

static header_state_t      s_header_kept;
static question_press_t    s_question_press;
static back_switch_state_t s_back_switch;
static appconf_t           s_settings; /* the host's settings, by the device's table */
/* The simulator stands for one application, which is its id here. */
#define SIM_APP_ID 1u

static void set_due(due_kind_t kind, int number, int64_t in_ms)
{
    deadline_id_t id = { .kind = (int)kind, .owner = 0, .number = number };
    deadline_table_set(&s_deadlines, id, monotonic_ms() + (in_ms > 0 ? in_ms : 0), true);
}

static void cancel_due(due_kind_t kind, int number)
{
    deadline_id_t id = { .kind = (int)kind, .owner = 0, .number = number };
    deadline_table_cancel(&s_deadlines, id);
}

/* What became of the request being delivered, as the device's poller keeps it: the status of
 * its end, whether an instance received that end, and whether a delivery found none. */
static struct {
    int  status;
    bool is_told;
    bool is_lost;
} s_outcome;

static void deliver(const app_delivery_t *delivery)
{
    bool is_more_of_an_answer = delivery->kind == APP_DELIVERY_PIECE &&
                                (delivery->flags & (HOST_DATA_FIRST | HOST_DATA_FAILED)) == 0;
    if (s_app_scene != NULL && (s_wm.current != s_app_scene || s_wm.suspended) && !delivery->only_on_screen &&
        !is_more_of_an_answer) {
        log_line('I', "sim", "%s is off the screen: loaded for this, and unloaded after it", s_options.app);
    }
    if (s_app_scene == NULL) {
        return;
    }
    app_abandoned_t result = app_deliver(&s_delivery, &s_wm, s_app_scene, delivery, monotonic_ms());
    bool            is_piece = delivery->kind == APP_DELIVERY_PIECE;
    bool is_end = delivery->kind == APP_DELIVERY_VALUES || delivery->kind == APP_DELIVERY_POLL_FAILED ||
                  (is_piece && (delivery->flags & (HOST_DATA_LAST | HOST_DATA_FAILED)) != 0);
    if (result.lost) {
        s_outcome.is_lost = true;
    }
    if (is_end) {
        s_outcome.status = delivery->http_status;
        s_outcome.is_told = !result.lost;
    }
}

/* ---- store: one folder per application, one file per key ---- */

static void store_path(char path[PATH_BYTES], const char *app_name, const char *key)
{
    /* A key may hold any printable character, a slash too; the file name is the key's bytes in hex. */
    int at = snprintf(path, PATH_BYTES, "%s/store/%s/", s_options.state, app_name);
    for (const char *c = key; *c != '\0' && at < PATH_BYTES - 3; c++) {
        at += snprintf(path + at, (size_t)(PATH_BYTES - at), "%02x", (unsigned char)*c);
    }
}

static void make_folders(const char *path)
{
    char made[PATH_BYTES];
    snprintf(made, sizeof made, "%s", path);
    for (char *slash = made + 1; *slash != '\0'; slash++) {
        if (*slash == '/') {
            *slash = '\0';
            mkdir(made, 0755);
            *slash = '/';
        }
    }
    mkdir(made, 0755);
}

/* A setting of the manifest that has nothing stored reads as its default, as
 * on the device. */
static int32_t default_of(const char *key, void *value, int32_t capacity)
{
    char preset[APP_SETTING_VALUE_MAX + 1];
    int  length = s_manifest_json != NULL
                      ? app_manifest_setting_default(s_manifest_json, key, preset, sizeof preset)
                      : -1;
    if (length < 0) {
        return HOST_ERR_NOT_FOUND;
    }
    if (length > capacity) {
        return HOST_ERR_NO_SPACE;
    }
    memcpy(value, preset, (size_t)length);
    return length;
}

static int32_t kv_get(const char *app_name, const char *key, void *value, int32_t capacity)
{
    char path[PATH_BYTES];
    store_path(path, app_name, key);
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return errno == ENOENT ? default_of(key, value, capacity) : HOST_ERR_FAILED;
    }
    int32_t result = HOST_ERR_FAILED;
    if (fseek(file, 0, SEEK_END) == 0) {
        long length = ftell(file);
        if (length > capacity) {
            result = HOST_ERR_NO_SPACE;
        } else if (length >= 0 && fseek(file, 0, SEEK_SET) == 0) {
            size_t read = fread(value, 1, (size_t)length, file);
            if (read == (size_t)length && !ferror(file)) {
                result = (int32_t)read;
            }
        }
    }
    return fclose(file) == 0 ? result : HOST_ERR_FAILED;
}

static bool stored_bytes(const char *app_name, const char *except_path, int32_t *bytes)
{
    char folder[PATH_BYTES];
    snprintf(folder, sizeof folder, "%s/store/%s", s_options.state, app_name);
    DIR *directory = opendir(folder);
    if (directory == NULL) {
        return false;
    }
    int32_t total = 0;
    bool    complete = false;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(directory);
        if (entry == NULL) {
            complete = errno == 0;
            break;
        }
        char        path[PATH_BYTES];
        struct stat found;
        snprintf(path, sizeof path, "%s/%s", folder, entry->d_name);
        if (entry->d_name[0] == '.' || strcmp(path, except_path) == 0) {
            continue;
        }
        if (stat(path, &found) != 0 || !S_ISREG(found.st_mode) || found.st_size < 0 ||
            found.st_size > HOST_KV_VALUE_MAX) {
            break;
        }
        total += (int32_t)app_space_kv_bytes((size_t)found.st_size);
        if (total > HOST_KV_TOTAL_MAX) {
            break;
        }
    }
    if (closedir(directory) != 0) {
        complete = false;
    }
    if (complete) {
        *bytes = total;
    }
    return complete;
}

/* `is_users`: written as the page writes a setting, which may set the server; the application may not. */
static int32_t kv_store(const char *app_name, const char *key, const void *value, int32_t length,
                        bool is_users)
{
    char path[PATH_BYTES], folder[PATH_BYTES];
    store_path(path, app_name, key);
    if (!is_users && s_manifest_json != NULL && app_manifest_is_server_setting(s_manifest_json, key)) {
        log_line('W', "sim", "%s: \"%s\" is the user's to set", app_name, key);
        return HOST_ERR_ARGUMENT;
    }
    if (length == 0 && !is_users) {
        return remove(path) == 0 || errno == ENOENT ? HOST_OK : HOST_ERR_FAILED;
    }
    snprintf(folder, sizeof folder, "%s/store/%s", s_options.state, app_name);
    make_folders(folder);
    int32_t used;
    if (!stored_bytes(app_name, path, &used)) {
        return HOST_ERR_FAILED;
    }
    if (used + (int32_t)app_space_kv_bytes((size_t)length) > HOST_KV_TOTAL_MAX) {
        log_line('W', "sim", "%s: \"%s\" is over what an application may keep", app_name, key);
        return HOST_ERR_NO_SPACE;
    }
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        return HOST_ERR_FAILED;
    }
    bool is_written = fwrite(value, 1, (size_t)length, file) == (size_t)length;
    return fclose(file) == 0 && is_written ? HOST_OK : HOST_ERR_FAILED;
}

/* What the application writes. */
static int32_t kv_set(const char *app_name, const char *key, const void *value, int32_t length)
{
    return kv_store(app_name, key, value, length, false);
}

/* A setting as the host puts it into an address: what is stored, or the
 * manifest's default when nothing is, as on the device. With a context, the item of a list a poll with "each" stands for. */
typedef struct {
    const char *key;
    const char *item;
} list_item_t;

static bool setting_of(void *context, const char *key, char *value, size_t value_size)
{
    const list_item_t *each = context;
    if (each != NULL && strcmp(key, each->key) == 0) {
        return snprintf(value, value_size, "%s", each->item) < (int)value_size;
    }
    int32_t length = kv_get(s_options.app, key, value, (int32_t)value_size - 1);
    if (length >= 0) {
        value[length] = '\0';
        return true;
    }
    return false;
}

/* ---- network: the build machine's, on a thread; mocks replace answers ---- */

typedef struct job {
    struct job  *next;
    bool         is_poll;
    bool         wants_values;
    bool         only_on_screen; /* a poll refused before network dispatch */
    int          format_policy;
    int          number; /* the poll's index, or the request's tag */
    int          method;
    poll_turn_t  poll_turn;
    int          poll_items;
    char         url[APP_URL_MAX + 1];
    uint64_t     generation;
    uint32_t     network_generation;
    char        *manifest;
    json_t      *host_values;
    app_header_t header_templates[APP_HEADERS_MAX];
    int          header_count;
    char         each_key[APP_SETTING_KEY_MAX + 1];
    char         each_value[APP_SETTING_VALUE_MAX + 1];
    char        *headers; /* "Name: value\n" each */
    char        *body_template;
    uint8_t     *body;
    size_t       body_length;
    char         pick[JSON_PICK_PATHS_MAX][JSON_PICK_PATH_MAX + 1];
    int          pick_count;
    int          item; /* of the list a poll with "each" goes over; -1: none */
    /* A TCP exchange (raw_tcp_send): `url` is its address, `body` its bytes, `method` GET. */
    bool is_exchange;
    bool is_answer_cut; /* no memory for a piece of an exchange's answer */
    int  quiet_ms, listen_ms;
    /* the answer */
    int                status;       /* HTTP, or a HOST_FAILED_* */
    bool               missing_mock; /* diagnostic delivered on the main thread */
    uint8_t           *answer;
    size_t             answer_length;
    host_answer_info_t response;
    answer_headers_t   response_headers;
    int64_t            response_at_ms;
} job_t;

static bool            s_network_connected = true;
static int             s_signal_bars = SIGNAL_BARS_NONE; /* set by POST /api/sim/signal */
static pthread_mutex_t s_jobs_lock = PTHREAD_MUTEX_INITIALIZER;
static int             s_requests_waiting; /* of the application's own: HOST_HTTP_PENDING_MAX */
static pthread_cond_t  s_jobs_waiting = PTHREAD_COND_INITIALIZER;
static job_t          *s_jobs_asked;
static job_t          *s_jobs_pending; /* owned by the main event loop */
static bool            s_job_active;
static uint64_t        s_generation;
static int             s_jobs_done[2]; /* a pipe: the thread writes a finished job's pointer */
static json_t         *s_mocks;
static char            s_mocks_folder[PATH_BYTES];

static const char *const METHODS[] = {
    "GET", "POST", "PUT", "DELETE", "PATCH", "HEAD", "PROPFIND", "REPORT"
};

/* A mock for the address: an exact key, or a key ending in "*" the address begins with. */
static const json_t *mock_for(const job_t *job)
{
    const json_t *mock;
    json_for_each(mock, s_mocks)
    {
        size_t        length = strlen(mock->name);
        bool          is_prefix = length > 0 && mock->name[length - 1] == '*';
        const json_t *method = json_get(mock, "method");
        const json_t *body = json_get(mock, "request_body");
        bool matches_request = (!json_is_string(method) || strcmp(method->text, METHODS[job->method]) == 0) &&
                               (!json_is_string(body) ||
                                (strlen(body->text) == job->body_length &&
                                 (job->body_length == 0 ||
                                  memcmp(body->text, job->body, job->body_length) == 0)));
        if (matches_request && (is_prefix ? strncmp(job->url, mock->name, length - 1) == 0
                                          : strcmp(job->url, mock->name) == 0)) {
            return mock;
        }
    }
    return NULL;
}

static void copy_answer_headers(answer_headers_t *kept, const json_t *headers)
{
    for (const json_t *field = headers != NULL ? headers->child : NULL; field != NULL; field = field->next) {
        if (field->name == NULL) {
            continue;
        }
        if (json_is_string(field)) {
            answer_headers_add(kept, field->name, field->text);
        } else if (json_is_array(field)) {
            for (const json_t *value = field->child; value != NULL; value = value->next) {
                if (json_is_string(value)) {
                    answer_headers_add(kept, field->name, value->text);
                }
            }
        }
    }
}

static int32_t content_length_of(const json_t *headers)
{
    for (const json_t *field = headers != NULL ? headers->child : NULL; field != NULL; field = field->next) {
        if (field->name == NULL || strcasecmp(field->name, "Content-Length") != 0) {
            continue;
        }
        const json_t *value = json_is_array(field) ? json_at(field, 0) : field;
        if (!json_is_string(value) || value->text[0] == '\0') {
            return -1;
        }
        int32_t length = 0;
        for (const char *digit = value->text; *digit != '\0'; digit++) {
            if (*digit < '0' || *digit > '9' || length > (INT32_MAX - (*digit - '0')) / 10) {
                return -1;
            }
            length = length * 10 + (*digit - '0');
        }
        return length;
    }
    return -1;
}

static void answer_from_mock(job_t *job, const json_t *mock)
{
    const json_t *status = json_get(mock, "status");
    const json_t *file = json_get(mock, "file");
    const json_t *body = json_get(mock, "body");
    const json_t *type = json_get(mock, "content_type");
    job->status = json_is_number(status) ? (int)status->number : 200;
    job->response.status = job->status;
    snprintf(job->response.content_type, sizeof job->response.content_type, "%s",
             json_is_string(type) ? type->text : "");
    if (json_is_string(type)) {
        answer_headers_type(&job->response_headers, type->text);
    }
    if (json_is_string(file)) {
        char path[PATH_BYTES];
        snprintf(path, sizeof path, "%s%s", file->text[0] == '/' ? "" : s_mocks_folder, file->text);
        FILE *opened = fopen(path, "rb");
        if (opened == NULL) {
            log_line('E', "sim", "mock file %s cannot be read: %s", path, strerror(errno));
            job->status = HOST_FAILED_NO_ANSWER;
            return;
        }
        if (fseek(opened, 0, SEEK_END) != 0) {
            fclose(opened);
            job->status = HOST_FAILED_NO_ANSWER;
            return;
        }
        long length = ftell(opened);
        if (length < 0 || length > INT32_MAX || fseek(opened, 0, SEEK_SET) != 0) {
            fclose(opened);
            job->status = HOST_FAILED_NO_ANSWER;
            return;
        }
        job->answer = malloc((size_t)length + 1);
        if (job->answer == NULL) {
            fclose(opened);
            job->status = HOST_FAILED_NO_MEMORY;
            return;
        }
        job->answer_length = fread(job->answer, 1, (size_t)length, opened);
        bool complete = job->answer_length == (size_t)length && !ferror(opened) && fgetc(opened) == EOF;
        fclose(opened);
        if (!complete) {
            job->status = HOST_FAILED_NO_ANSWER;
            return;
        }
    } else if (json_is_string(body)) {
        job->answer_length = strlen(body->text);
        job->answer = malloc(job->answer_length + 1);
        if (job->answer == NULL) {
            job->status = HOST_FAILED_NO_MEMORY;
            return;
        }
        memcpy(job->answer, body->text, job->answer_length);
    }
    const json_t *headers = json_get(mock, "headers");
    job->response.length = content_length_of(headers);
    copy_answer_headers(&job->response_headers, headers);
    int64_t response_time = unix_now();
    job->response_at_ms = monotonic_ms();
    for (const json_t *field = headers != NULL ? headers->child : NULL; field != NULL; field = field->next) {
        for (const json_t *value = json_is_array(field) ? field->child : field; value != NULL;
             value = json_is_array(field) ? value->next : NULL) {
            if (field->name != NULL && json_is_string(value)) {
                answer_info_header(&job->response, field->name, value->text, response_time);
            }
        }
    }
}

/* Memory the simulator cannot go on without: a failure ends the process. */
static void *allocate(size_t size)
{
    void *memory = malloc(size);
    if (memory == NULL) {
        fprintf(stderr, "perinkpheral-sim: out of memory\n");
        exit(EXIT_FAILURE);
    }
    return memory;
}

/* ---- base64, for bodies on their way to the network and back ---- */

static const char BASE64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static char *base64_encode(const uint8_t *bytes, size_t length)
{
    char  *text = allocate((length + 2) / 3 * 4 + 1);
    size_t out = 0;
    for (size_t i = 0; i < length; i += 3) {
        uint32_t group = (uint32_t)bytes[i] << 16 | (i + 1 < length ? (uint32_t)bytes[i + 1] << 8 : 0) |
                         (i + 2 < length ? bytes[i + 2] : 0);
        text[out++] = BASE64[group >> 18 & 63];
        text[out++] = BASE64[group >> 12 & 63];
        text[out++] = i + 1 < length ? BASE64[group >> 6 & 63] : '=';
        text[out++] = i + 2 < length ? BASE64[group & 63] : '=';
    }
    text[out] = '\0';
    return text;
}

static uint8_t *base64_decode(const char *text, size_t *length)
{
    size_t   size = strlen(text);
    uint8_t *bytes = allocate(size / 4 * 3 + 1);
    uint32_t group = 0;
    int      bits = 0;
    *length = 0;
    for (const char *at = text; *at != '\0' && *at != '='; at++) {
        const char *found = strchr(BASE64, *at);
        if (found == NULL) {
            continue;
        }
        group = group << 6 | (uint32_t)(found - BASE64);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            bytes[(*length)++] = (uint8_t)(group >> bits);
        }
    }
    return bytes;
}

/* ---- fetcher protocol: a request a line out, an answer a line in ---- */

static FILE *s_fetcher_in;
static FILE *s_fetcher_out;

/* The network of the program that started the simulator, over TCP on a local port.
 * The CLion plugin answers there in the IDE's process, which the system lets into the local network. */
static bool connect_fetcher(void)
{
    int                fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in address = { .sin_family = AF_INET,
                                   .sin_port = htons((uint16_t)s_options.fetcher_port) };
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (fd < 0 || connect(fd, (struct sockaddr *)&address, sizeof address) != 0) {
        if (fd >= 0) {
            close(fd);
        }
        return false;
    }
    s_fetcher_in = fdopen(dup(fd), "w");
    s_fetcher_out = fdopen(fd, "r");
    return s_fetcher_in != NULL && s_fetcher_out != NULL;
}

/* No port, no network: every request is "no network", as on a device off its Wi-Fi. */
static bool start_fetcher(void)
{
    return s_options.fetcher_port > 0 && connect_fetcher();
}

static void stop_fetcher(void)
{
    if (s_fetcher_in != NULL) {
        fclose(s_fetcher_in);
    }
    if (s_fetcher_out != NULL) {
        fclose(s_fetcher_out);
    }
    s_fetcher_in = s_fetcher_out = NULL;
}

static void copy_answer_header(const json_t *headers, const char *name, char *to, size_t size)
{
    const json_t *value = json_get(headers, name);
    if (json_is_array(value)) {
        value = json_at(value, 0);
    }
    if (json_is_string(value)) {
        snprintf(to, size, "%s", value->text);
    }
}

static json_t *headers_of(char *lines)
{
    json_t *headers = json_new_object();
    for (char *line = lines; line != NULL && *line != '\0';) {
        char *end = strchr(line, '\n');
        if (end != NULL) {
            *end = '\0';
        }
        char *colon = strchr(line, ':');
        if (colon != NULL) {
            *colon = '\0';
            json_add_string(headers, line, colon[1] == ' ' ? colon + 2 : colon + 1);
            *colon = ':';
        }
        if (end != NULL) {
            *end = '\n';
        }
        line = end != NULL ? end + 1 : NULL;
    }
    return headers;
}

/* One exchange with the network: the answer, and where a redirect leads (`next`, empty
 * when nowhere). */
static void exchange(job_t *job, char *next, size_t next_size)
{
    next[0] = '\0';
    job->response.length = -1;
    const json_t *mock = mock_for(job);
    if (mock != NULL) {
        answer_from_mock(job, mock);
        return;
    }
    if (s_options.mocks != NULL) {
        job->missing_mock = true;
        job->status = HOST_FAILED_NO_ANSWER;
        return;
    }
    if (s_fetcher_in == NULL && !start_fetcher()) {
        job->status = HOST_FAILED_NO_NETWORK;
        return;
    }
    json_t *asked = json_new_object();
    json_add_string(asked, "method", METHODS[job->method]);
    json_add_string(asked, "url", job->url);
    json_add_item(asked, "headers", headers_of(job->headers));
    char *body = base64_encode(job->body, job->body_length);
    json_add_string(asked, "body", body);
    free(body);
    json_add_number(asked, "max", job->wants_values ? HOST_ANSWER_MAX : HOST_ANSWER_PIECES_MAX);
    /* Values are picked: a refusal keeps its status however its page arrives, as on the device. */
    json_add_bool(asked, "values", job->wants_values);
    json_add_bool(asked, "headerEvents", true);
    json_add_number(asked, "formatPolicy", job->format_policy);
    json_add_number(asked, "rawMax", HOST_ANSWER_PIECES_MAX);
    /* The application's own certificate authorities, as files: trusted for its requests beside
     * the computer's, as on the device. */
    char files[MANIFEST_CERTIFICATES_MAX][MANIFEST_FILE_NAME_MAX + 1];
    int  trusted = job->manifest != NULL
                       ? app_manifest_certificates(job->manifest, files, MANIFEST_CERTIFICATES_MAX)
                       : 0;
    if (trusted > 0) {
        json_t *trust = json_new_array();
        for (int i = 0; i < trusted; i++) {
            /* Absolute: the network side runs in another process, from another folder. */
            char path[PATH_BYTES * 2], whole[PATH_MAX];
            snprintf(path, sizeof path, "%s/%s/%s", s_options.apps, s_options.app, files[i]);
            json_array_add(trust, json_new_string(realpath(path, whole) != NULL ? whole : path));
        }
        json_add_item(asked, "trust", trust);
    }
    json_add_number(asked, "timeout", REQUEST_TIMEOUT_S);
    char *line = json_print(asked);
    json_free(asked);
    bool is_sent = fprintf(s_fetcher_in, "%s\n", line) > 0 && fflush(s_fetcher_in) == 0;
    free(line);
    char   *answer_line = NULL;
    size_t  capacity = 0;
    int64_t response_time = unix_now();
    job->response_at_ms = monotonic_ms();
    bool    headers_received = false;
    json_t *answer = NULL;
    while (is_sent && getline(&answer_line, &capacity, s_fetcher_out) > 0) {
        int64_t received_time = unix_now();
        int64_t received_ms = monotonic_ms();
        answer = json_parse(answer_line);
        const json_t *event = json_get(answer, "event");
        if (!headers_received) {
            response_time = received_time;
            job->response_at_ms = received_ms;
        }
        if (!json_is_string(event) || strcmp(event->text, "headers") != 0) {
            break;
        }
        headers_received = true;
        json_free(answer);
        answer = NULL;
    }
    free(answer_line);
    if (answer == NULL) {
        /* The network is gone: it is asked again for the next request. */
        stop_fetcher();
        job->status = HOST_FAILED_NO_ANSWER;
        return;
    }
    const json_t *status = json_get(answer, "status");
    job->status = json_is_number(status) ? (int)status->number : HOST_FAILED_NO_ANSWER;
    host_answer_info_t *response = &job->response;
    const json_t       *http_status = json_get(answer, "httpStatus");
    response->status = json_is_number(http_status) ? (int32_t)http_status->number : job->status;
    const json_t *got_headers = json_get(answer, "headers");
    copy_answer_headers(&job->response_headers, got_headers);
    const json_t *mime = json_get(answer, "mimeFormat");
    if (json_is_number(mime) && mime->number >= 0 && mime->number <= 2) {
        job->response_headers.type_seen = true;
        job->response_headers.mime_format = (unsigned)mime->number;
    }
    const json_t *metadata_headers = json_get(answer, "metadata");
    if (metadata_headers == NULL) {
        metadata_headers = got_headers;
    }
    if (json_is_true(json_get(answer, "headers_overflow"))) {
        job->response_headers.overflow = true;
    }
    copy_answer_header(metadata_headers, "content-type", response->content_type,
                       sizeof response->content_type);
    copy_answer_header(metadata_headers, "etag", response->etag, sizeof response->etag);
    copy_answer_header(metadata_headers, "last-modified", response->last_modified,
                       sizeof response->last_modified);
    copy_answer_header(metadata_headers, "location", response->location, sizeof response->location);
    copy_answer_header(metadata_headers, "link", response->link, sizeof response->link);
    response->length = content_length_of(metadata_headers);
    for (const json_t *field = metadata_headers != NULL ? metadata_headers->child : NULL; field != NULL;
         field = field->next) {
        const json_t *value = json_is_array(field) ? json_at(field, 0) : field;
        if (field->name != NULL && json_is_string(value)) {
            answer_info_header(response, field->name, value->text, response_time);
        }
    }
    const json_t *content = json_get(answer, "body");
    if (json_is_string(content)) {
        job->answer = base64_decode(content->text, &job->answer_length);
    }
    const json_t *where = json_get(answer, "next");
    if (json_is_string(where) && snprintf(next, next_size, "%s", where->text) >= (int)next_size) {
        next[0] = '\x01'; /* an address too long to follow: refused, as on the device */
        next[1] = '\0';
    }
    json_free(answer);
}

/* The bytes of a TCP exchange as they come, kept whole for the delivery on the main thread. */
static bool keep_exchange_piece(void *context, const uint8_t *data, size_t length, int flags)
{
    (void)flags;
    job_t   *job = context;
    uint8_t *grown = realloc(job->answer, job->answer_length + length + 1);
    if (grown == NULL) {
        job->is_answer_cut = true; /* the transport does not ask whether the last piece was kept */
        return false;
    }
    job->answer = grown;
    if (length > 0) {
        memcpy(job->answer + job->answer_length, data, length);
    }
    job->answer_length += length;
    return true;
}

/* A TCP exchange as the device makes it (poller_session.c): a mock under its address answers it;
 * without mocks it is made by the device's own code on the computer's network. Its pieces carry
 * status 0, no length and no headers. */
static void exchange_bytes(job_t *job)
{
    const json_t *mock = mock_for(job);
    if (mock != NULL) {
        answer_from_mock(job, mock);
        if (job->status > 0) {
            job->status = 0;
        }
    } else if (s_options.mocks != NULL) {
        job->missing_mock = true;
        job->status = HOST_FAILED_NO_ANSWER;
    } else {
        char name[APP_SETTING_VALUE_MAX + 1];
        int  port = 0;
        if (!app_manifest_tcp_address(job->url, name, sizeof name, &port)) {
            job->status = HOST_FAILED_NOT_ALLOWED;
        } else if (s_fetcher_in == NULL && !start_fetcher()) {
            /* Run without a network, as an HTTP request is: no exchange leaves this computer. */
            job->status = HOST_FAILED_NO_NETWORK;
        } else {
            static uint8_t piece[HOST_DATA_CHUNK_MAX], next[HOST_DATA_CHUNK_MAX]; /* one job at a time */
            poller_tcp_exchange_t exchange = {
                .name = name,
                .port = port,
                .data = job->body,
                .data_length = (int)job->body_length,
                .quiet_ms = job->quiet_ms,
                .listen_ms = job->listen_ms,
                .connect_ms = HOST_TCP_CONNECT_MS,
                .answer_max = HOST_TCP_ANSWER_MAX,
                .piece = piece,
                .next = next,
                .now_ms = monotonic_ms,
                .deliver = keep_exchange_piece,
                .context = job,
            };
            int result = poller_tcp_exchange(&exchange);
            job->status = result == POLLER_TCP_UNWANTED || job->is_answer_cut ? HOST_FAILED_NO_MEMORY
                          : result == POLLER_TCP_DONE                         ? 0
                                                                              : result;
        }
    }
    if (job->answer_length > HOST_TCP_ANSWER_MAX && job->status == 0) {
        job->status = HOST_FAILED_TOO_LARGE;
    }
    memset(&job->response, 0, sizeof job->response);
    job->response.status = job->status;
    job->response.length = -1;
    answer_headers_reset(&job->response_headers);
    job->response_headers.raw_only = true;
    job->response_at_ms = monotonic_ms();
}

#define REDIRECTS_MAX 3

static bool job_setting(void *context, const char *key, char *value, size_t value_size)
{
    const job_t  *job = context;
    const json_t *stored = json_get(job->host_values, key);
    return json_is_string(stored) && snprintf(value, value_size, "%s", stored->text) < (int)value_size;
}

static void free_job(job_t *job);
static void exchange_bytes(job_t *job);

/* A request as the device makes it (poller_net.c): a GET that is answered with a redirect is
 * asked again where it says, three times at most; one with a body is not sent twice. A
 * request of the application's own stays inside its manifest's "hosts", and the headers it
 * gave stay with the named host and are dropped on a downgrade from TLS. */
static void fetch(job_t *job)
{
    if (job->status < 0) {
        job->response.status = job->status;
        job->response.length = -1;
        job->response_headers.raw_only = job->is_exchange;
        return;
    }
    if (job->is_exchange) {
        exchange_bytes(job);
        return;
    }
    char first[APP_URL_MAX + 1];
    snprintf(first, sizeof first, "%s", job->url);
    for (int hop = 0;; hop++) {
        char next[APP_URL_MAX + 1];
        exchange(job, next, sizeof next);
        if (job->method == HOST_HTTP_HEAD) {
            job->answer_length = 0;
        }
        int  code = job->status;
        bool is_redirect = code == 301 || code == 302 || code == 303 || code == 307 || code == 308;
        if (job->method != HOST_HTTP_GET || !is_redirect || next[0] == '\0' || hop == REDIRECTS_MAX) {
            return;
        }
        bool from_https = strncmp(job->url, "https://", sizeof "https://" - 1) == 0;
        bool to_tcp = app_manifest_has_tcp_scheme(next);
        if (to_tcp && from_https) {
            return; /* as the device: a downgrade is not followed, the redirect is the answer */
        }
        bool is_refused = next[0] == '\x01' || to_tcp;
        if (!is_refused && !job->is_poll && !app_manifest_is_same_host(first, next)) {
            is_refused = !app_manifest_allows_url(job->manifest, next, job_setting, job);
        }
        if (!is_refused && !app_manifest_redirect_keeps_headers(first, next, from_https)) {
            free(job->headers);
            job->headers = NULL;
        }
        free(job->answer);
        job->answer = NULL;
        job->answer_length = 0;
        memset(&job->response, 0, sizeof job->response);
        answer_headers_reset(&job->response_headers);
        if (is_refused) {
            /* Said in the log by deliver_to_app(), on the thread the log belongs to. */
            job->status = HOST_FAILED_NOT_ALLOWED;
            job->response.status = job->status;
            job->response.length = -1;
            return;
        }
        snprintf(job->url, sizeof job->url, "%s", next);
    }
}

static void *network_thread(void *unused)
{
    (void)unused;
    for (;;) {
        pthread_mutex_lock(&s_jobs_lock);
        while (s_jobs_asked == NULL) {
            pthread_cond_wait(&s_jobs_waiting, &s_jobs_lock);
        }
        job_t *job = s_jobs_asked;
        s_jobs_asked = job->next;
        pthread_mutex_unlock(&s_jobs_lock);
        fetch(job);
        if (write(s_jobs_done[1], &job, sizeof job) != (ssize_t)sizeof job) {
            free_job(job);
        }
    }
    return NULL;
}

/* One at a time for the whole device, as the device asks them. */
static void send_request(job_t *job)
{
    job->generation = s_generation;
    job_t **last = &s_jobs_pending;
    while (*last != NULL) {
        last = &(*last)->next;
    }
    *last = job;
}

static void free_job(job_t *job)
{
    free(job->manifest);
    json_free(job->host_values);
    free(job->headers);
    free(job->body_template);
    free(job->body);
    free(job->answer);
    free(job);
}

static void reset_jobs(void)
{
    s_generation++;
    while (s_jobs_pending != NULL) {
        job_t *job = s_jobs_pending;
        s_jobs_pending = job->next;
        free_job(job);
    }
    s_requests_waiting = 0;
}

static bool add_header(char **headers, const char *name, const char *value);

/* Settings saves and application writes cannot interleave with preparation here. */
static void prepare_job(job_t *job)
{
    if (job->status < 0) {
        return;
    }
    job->network_generation = s_network_generation;
    job->manifest = strdup(s_manifest_json);
    job->host_values = json_new_object();
    if (job->manifest == NULL || job->host_values == NULL) {
        job->status = HOST_FAILED_NO_MEMORY;
        return;
    }
    json_t       *root = json_parse(job->manifest);
    const json_t *setting;
    json_for_each(setting, json_get(root, "settings"))
    {
        const json_t *key = json_get(setting, "key");
        char          value[APP_SETTING_VALUE_MAX + 1];
        if (json_is_string(key) && setting_of(NULL, key->text, value, sizeof value)) {
            json_add_string(job->host_values, key->text, value);
        }
    }
    json_free(root);
    list_item_t each = { .key = job->each_key, .item = job->each_value };
    if (job->is_poll) {
        char url[APP_URL_MAX + 1];
        if (!text_template_fill_url(job->url, setting_of, job->each_key[0] != '\0' ? &each : NULL, url,
                                    sizeof url) ||
            url[0] == '\0') {
            job->status = HOST_FAILED_NOT_READY;
            return;
        }
        snprintf(job->url, sizeof job->url, "%s", url);
    }
    if (!job->is_poll && !app_manifest_allows_url(job->manifest, job->url, job_setting, job)) {
        job->status = errno == ENOMEM ? HOST_FAILED_NO_MEMORY : HOST_FAILED_NOT_ALLOWED;
        return;
    }
    /* A TCP address is no URL of an HTTP request, and the reverse (poller_session.c). */
    if (!app_manifest_address_fits(job->url, job->is_exchange)) {
        job->status = HOST_FAILED_NOT_READY;
        return;
    }
    for (int i = 0; i < job->header_count; i++) {
        char value[APP_HEADER_VALUE_MAX + 1];
        if (!text_template_fill(job->header_templates[i].value, setting_of,
                                job->each_key[0] != '\0' ? &each : NULL, value, sizeof value) ||
            strpbrk(value, "\r\n") != NULL) {
            job->status = HOST_FAILED_NOT_READY;
            return;
        }
        if (!add_header(&job->headers, job->header_templates[i].name, value)) {
            job->status = HOST_FAILED_NO_MEMORY;
            return;
        }
    }
    if (job->body_template != NULL) {
        char body[APP_POLL_BODY_MAX + 1];
        if (!text_template_fill_body(job->body_template, setting_of, job->each_key[0] != '\0' ? &each : NULL,
                                     body, sizeof body)) {
            job->status = HOST_FAILED_NOT_READY;
            return;
        }
        job->body_length = strlen(body);
        job->body = (uint8_t *)strdup(body);
        if (job->body == NULL) {
            job->status = HOST_FAILED_NO_MEMORY;
        }
    }
}

static job_t *next_poll_job(void);
static void   finish_poll(job_t *job);

static void dispatch_job(void)
{
    if (s_job_active) {
        return;
    }
    job_t *job = NULL;
    if (s_last_job_was_request || s_jobs_pending == NULL) {
        job = next_poll_job();
    }
    if (job == NULL && s_jobs_pending != NULL) {
        job = s_jobs_pending;
        s_jobs_pending = job->next;
        job->next = NULL;
    }
    if (job == NULL) {
        return;
    }
    s_last_job_was_request = !job->is_poll;
    prepare_job(job);
    job->only_on_screen = job->is_poll && job->status == HOST_FAILED_NO_MEMORY;
    s_job_active = true;
    pthread_mutex_lock(&s_jobs_lock);
    s_jobs_asked = job;
    pthread_cond_signal(&s_jobs_waiting);
    pthread_mutex_unlock(&s_jobs_lock);
}

static bool accepts_job(const job_t *job)
{
    return job->generation == s_generation;
}

/* An answer to the application, as the device gives one: the values it
 * picked, or the answer in pieces of HOST_DATA_CHUNK_MAX. */
static void deliver_to_app(job_t *job)
{
    job->response_headers.head_response = job->method == HOST_HTTP_HEAD;
    if (job->is_poll && job->response.status > 0) {
        int32_t cooldown_s = answer_poll_cooldown(&job->response);
        if (cooldown_s > 0) {
            int64_t until_ms = job->response_at_ms + (int64_t)cooldown_s * MS_PER_SECOND;
            if (until_ms > s_poll_cooldown_until_ms) {
                s_poll_cooldown_until_ms = until_ms;
            }
            poll_rounds_throttled(&s_poll_rounds, SIM_APP_ID);
            job->poll_items = 0;
        }
    }
    if (job->missing_mock) {
        log_line('E', "sim", "no mock matches %s %s; network disabled by --mocks",
                 job->is_exchange ? "TCP" : METHODS[job->method], job->url);
    }
    if (job->status == HOST_FAILED_NOT_ALLOWED) {
        log_line('W', "sim", "%s: a request to a host its manifest does not list", s_options.app);
    }
    /* Only an explicit network loss simulates losing Wi-Fi. A server's
     * failure leaves the connection alone; any HTTP answer proves it is back. */
    if ((job->status == HOST_FAILED_NO_NETWORK && job->network_generation == s_network_generation) ||
        job->status > 0) {
        bool connected = job->status > 0;
        if (connected != s_network_connected) {
            s_network_connected = connected;
            if (!connected) {
                s_signal_bars = SIGNAL_BARS_NONE; /* as status.c: a new connection starts anew */
            }
            wm_invalidate(&s_wm, WM_CHANGED_BY_DATA);
        }
    }
    const char *kind = job->is_poll ? "poll" : "request";
    char        item[16] = "";
    if (job->item >= 0) {
        snprintf(item, sizeof item, ", item %d", job->item);
    }
    if (!job->is_poll) {
        s_requests_waiting--;
    }
    if (job->status < 0) {
        log_line('W', "sim", "%s/%s %d%s: failed (%d)", s_options.app, kind, job->number, item, job->status);
        /* A picked poll keeps its callback after preparation or transport fails,
         * including a failure after non-JSON response headers. */
        bool           picked = job->wants_values;
        app_delivery_t failed = {
            .kind = picked ? APP_DELIVERY_VALUES : APP_DELIVERY_PIECE,
            .request = job->number,
            .http_status = job->status,
            .flags = HOST_DATA_FAILED,
            .only_on_screen = job->only_on_screen,
            .headers = &job->response_headers,
            .response = &job->response,
            .has_item = job->item >= 0,
            .item = job->item,
        };
        deliver(&failed);
        return;
    }
    if (job->is_exchange) {
        log_line('I', "sim", "%s/%s %d: TCP exchange, %zu bytes", s_options.app, kind, job->number,
                 job->answer_length);
    } else {
        log_line('I', "sim", "%s/%s %d%s: HTTP %d, %zu bytes", s_options.app, kind, job->number, item,
                 job->status, job->answer_length);
    }
    if (job->method == HOST_HTTP_HEAD) {
        job->answer_length = 0;
    }
    if (job->wants_values) {
        const char *paths[JSON_PICK_PATHS_MAX];
        for (int i = 0; i < job->pick_count; i++) {
            paths[i] = job->pick[i];
        }
        static json_pick_t pick;
        static char        list[HOST_LIST_BYTES];
        json_pick_init(&pick, paths, job->pick_count);
        json_pick_lists(&pick, list, sizeof list);
        bool too_large = job->answer_length > HOST_ANSWER_MAX;
        bool is_json = !too_large && json_pick_feed(&pick, (const char *)job->answer, job->answer_length);
        is_json = job->method == HOST_HTTP_HEAD ||
                  (json_pick_finish(&pick) && is_json); /* as the device: a document that ends whole */
        if (json_pick_is_cut(&pick)) {
            log_line('W', "sim", "%s/%s %d: list elements beyond %d bytes were dropped", s_options.app, kind,
                     job->number, HOST_LIST_BYTES);
        }
        bool is_ok = job->status >= 200 && job->status <= 299;
        if (!is_json && !is_ok) {
            /* as the device: a refusal keeps its status and gives no values */
            json_pick_init(&pick, paths, job->pick_count);
        }
        app_delivery_t delivery = {
            .kind = APP_DELIVERY_VALUES,
            .request = job->number,
            .http_status = is_json || !is_ok ? job->status
                           : too_large       ? HOST_FAILED_TOO_LARGE
                                             : HOST_FAILED_NO_ANSWER,
            .response = &job->response,
            .headers = &job->response_headers,
            .picked = &pick,
            .has_item = job->item >= 0,
            .item = job->item,
        };
        deliver(&delivery);
        return;
    }
    if (job->answer_length > HOST_ANSWER_PIECES_MAX) {
        app_delivery_t failed = { .kind = APP_DELIVERY_PIECE,
                                  .request = job->number,
                                  .http_status = HOST_FAILED_TOO_LARGE,
                                  .flags = HOST_DATA_FAILED,
                                  .response = &job->response,
                                  .headers = &job->response_headers,
                                  .has_item = job->item >= 0,
                                  .item = job->item };
        deliver(&failed);
        return;
    }
    size_t at = 0;
    do {
        size_t piece = job->answer_length - at;
        if (piece > HOST_DATA_CHUNK_MAX) {
            piece = HOST_DATA_CHUNK_MAX;
        }
        int flags = (at == 0 ? HOST_DATA_FIRST : 0) | (at + piece == job->answer_length ? HOST_DATA_LAST : 0);
        app_delivery_t delivery = {
            .kind = APP_DELIVERY_PIECE,
            .request = job->number,
            .http_status = job->status,
            .response = &job->response,
            .headers = &job->response_headers,
            .data = job->answer + at,
            .length = piece,
            .flags = flags,
            .has_item = job->item >= 0,
            .item = job->item,
        };
        deliver(&delivery);
        at += piece;
    } while (at < job->answer_length);
}

static bool add_header(char **headers, const char *name, const char *value)
{
    size_t had = *headers != NULL ? strlen(*headers) : 0;
    size_t more = strlen(name) + strlen(value) + 3;
    char  *grown = realloc(*headers, had + more + 1);
    if (grown != NULL) {
        snprintf(grown + had, more + 1, "%s: %s\n", name, value);
        *headers = grown;
    }
    return grown != NULL;
}

/* One request of a poll: for item `item` of the list it goes over, or -1. */
static job_t *start_poll_request(const app_poll_t *poll, int number, const list_item_t *each, int item)
{
    job_t *job = calloc(1, sizeof *job);
    if (job == NULL) {
        app_delivery_t failed = { .kind = APP_DELIVERY_POLL_FAILED,
                                  .request = number,
                                  .http_status = HOST_FAILED_NO_MEMORY,
                                  .only_on_screen = true };
        deliver(&failed);
        return NULL;
    }
    job->is_poll = true;
    job->number = number;
    job->item = item;
    job->method = poll->method;
    job->body_template = strdup(poll->body);
    if (job->body_template == NULL) {
        job->status = HOST_FAILED_NO_MEMORY;
    }
    job->format_policy = poll->response_format;
    job->wants_values = poll->pick_count > 0;
    job->pick_count = poll->pick_count;
    memcpy(job->pick, poll->pick, sizeof poll->pick);
    /* Poll destinations and credentials must use the same settings at send time. */
    snprintf(job->url, sizeof job->url, "%s", poll->url);
    job->header_count = poll->header_count;
    memcpy(job->header_templates, poll->headers, sizeof job->header_templates);
    if (each != NULL) {
        snprintf(job->each_key, sizeof job->each_key, "%s", each->key);
        snprintf(job->each_value, sizeof job->each_value, "%s", each->item);
    }
    job->generation = s_generation;
    job->network_generation = s_network_generation;
    return job;
}

/* A poll: one request, or one for every item of the list it goes over. */
static job_t *start_poll(int number, int item, int *items)
{
    static app_poll_t poll;
    if (app_manifest_parse_poll(s_manifest_json, number, &poll) != APP_MANIFEST_OK) {
        return NULL;
    }
    char list[APP_SETTING_VALUE_MAX + 1];
    if (poll.each_key[0] == '\0' || !setting_of(NULL, poll.each_key, list, sizeof list) || list[0] == '\0') {
        return start_poll_request(&poll, number, NULL, -1);
    }
    *items = 1;
    for (const char *at = list; *at != '\0'; at++) {
        if (*at == '\n') {
            (*items)++;
        }
    }
    char *at = list;
    for (int index = 0; at != NULL; index++) {
        char *end = strchr(at, '\n');
        if (end != NULL) {
            *end = '\0';
        }
        if (index == item) {
            char list_item[APP_LIST_ITEM_MAX + 1];
            snprintf(list_item, sizeof list_item, "%s", at);
            const char *value;
            if (!app_manifest_poll_matches(&poll, list_item, &value)) {
                return NULL;
            }
            list_item_t each = { .key = poll.each_key, .item = value };
            return start_poll_request(&poll, number, &each, item);
        }
        at = end != NULL ? end + 1 : NULL;
    }
    return NULL;
}

/* Recovery after a failed request, as the device's poller does it: the automatic polls are
 * brought forward by one step per round of failures, an answer ends the row, a lost connection
 * leaves them to the reconnection. */
static int     s_failures;
static int64_t s_recovery_ms;

static void settle_outcome(int status, bool is_interrupted, bool is_exchange_told)
{
    poll_outcome_t outcome = is_interrupted     ? POLL_OUTCOME_RETRY
                             : is_exchange_told ? poll_exchange_outcome(status)
                                                : poll_recovery_outcome(status);
    if (outcome == POLL_OUTCOME_OK) {
        s_failures = 0;
        s_recovery_ms = 0;
        return;
    }
    bool is_offline = !is_interrupted && status == HOST_FAILED_NO_NETWORK;
    if (outcome != POLL_OUTCOME_RETRY && !is_offline) {
        return;
    }
    int64_t now_ms = monotonic_ms(), delay_ms = 0;
    if (!is_offline && now_ms < s_recovery_ms) {
        delay_ms = s_recovery_ms - now_ms;
    } else if (!is_offline) {
        delay_ms = poll_recovery_delay_ms(s_failures);
        if (delay_ms == 0) {
            return;
        }
        s_failures++;
        if (delay_ms < s_poll_schedule.floor_ms) {
            delay_ms = s_poll_schedule.floor_ms;
        }
        if (delay_ms < s_poll_cooldown_until_ms - now_ms) {
            delay_ms = s_poll_cooldown_until_ms - now_ms;
        }
        s_recovery_ms = now_ms + delay_ms;
    }
    for (int poll = 0; poll < s_manifest.poll_count; poll++) {
        if (app_manifest_poll_is_manual(&s_manifest, poll)) {
            continue;
        }
        deadline_id_t id = { .kind = (int)DUE_POLL, .owner = 0, .number = poll };
        int64_t       when = deadline_table_when(&s_deadlines, id);
        if (is_offline) {
            poll_schedule_network_failed(&s_poll_schedule, SIM_APP_ID, poll);
        } else if (!poll_schedule_is_wanted(&s_poll_schedule, SIM_APP_ID, poll) &&
                   (when == DEADLINE_NONE || when - now_ms > delay_ms)) {
            set_due(DUE_POLL, poll, delay_ms);
        }
    }
}

/* Whether a setting with "required": true has no value. */
static int stored_setting(void *context, const char *key)
{
    (void)context;
    char path[PATH_BYTES];
    store_path(path, s_options.app, key);
    struct stat found;
    if (stat(path, &found) != 0) {
        return errno == ENOENT ? APP_SETTING_NOT_STORED : APP_SETTING_UNKNOWN;
    }
    return found.st_size > 0 ? APP_SETTING_STORED : APP_SETTING_STORED_EMPTY;
}

static int unset_settings(const char *app_name)
{
    (void)app_name;
    return s_manifest_json != NULL ? app_manifest_unset_settings(s_manifest_json, stored_setting, NULL) : -1;
}

static void finish_poll(job_t *job)
{
    bool transport_failed = (job->response.status <= 0 ||
                             (job->response.status >= 200 && job->response.status < 300)) &&
                            (job->status == HOST_FAILED_NO_NETWORK || job->status == HOST_FAILED_NO_ANSWER ||
                             job->status == HOST_FAILED_TIMEOUT);
    int  poll = job->number;
    if (!poll_rounds_answered(&s_poll_rounds, &job->poll_turn, transport_failed ? 0 : job->poll_items)) {
        return;
    }
    if (transport_failed) {
        poll_schedule_network_failed(&s_poll_schedule, SIM_APP_ID, poll);
        if (job->network_generation != s_network_generation && s_network_connected) {
            poll_schedule_network_is_back(&s_poll_schedule);
        }
    }
    uint32_t pace_ms = poll_schedule_pace_ms(&s_poll_schedule, SIM_APP_ID, poll);
    if (pace_ms > 0 && !poll_schedule_is_due_soon(&s_poll_schedule, SIM_APP_ID, poll)) {
        int64_t cooldown_ms = s_poll_cooldown_until_ms - monotonic_ms();
        set_due(DUE_POLL, poll, cooldown_ms > pace_ms ? cooldown_ms : pace_ms);
    }
}

static job_t *next_poll_job(void)
{
    poll_turn_t turn;
    while (poll_rounds_next(&s_poll_rounds, poll_schedule_next_wanted(&s_poll_schedule), &turn)) {
        int64_t cooldown_ms = s_poll_cooldown_until_ms - monotonic_ms();
        if (cooldown_ms > 0) {
            set_due(DUE_POLL, turn.poll, cooldown_ms);
            poll_schedule_answered(&s_poll_schedule, SIM_APP_ID, turn.poll);
            poll_schedule_due_soon(&s_poll_schedule, SIM_APP_ID, turn.poll);
            poll_rounds_answered(&s_poll_rounds, &turn, 0);
            continue;
        }
        if (turn.throttled) {
            job_t ended = { .number = turn.poll, .poll_turn = turn };
            finish_poll(&ended);
            continue;
        }
        if (!turn.is_continuation) {
            poll_schedule_answered(&s_poll_schedule, SIM_APP_ID, turn.poll);
            cancel_due(DUE_POLL, turn.poll);
        }
        int  items = 0;
        bool is_manual = app_manifest_poll_is_manual(&s_manifest, turn.poll);
        /* An application that is not set up has nothing to ask with; a refresh poll is the
         * application's own requests. */
        if (s_manifest.has_required_settings && !is_manual &&
            (unset_settings(NULL) & APP_SETTINGS_REQUIRED_UNSET) != 0) {
            job_t waiting = { .number = turn.poll, .poll_turn = turn };
            finish_poll(&waiting);
            continue;
        }
        if ((s_manifest.refresh_polls & (1u << turn.poll)) != 0) {
            log_line('I', "sim", "%s/poll %d: due, the application asks", s_options.app, turn.poll);
            app_delivery_t due = { .kind = APP_DELIVERY_REFRESH, .request = turn.poll };
            deliver(&due);
            job_t asked = { .number = turn.poll, .poll_turn = turn };
            finish_poll(&asked);
            continue;
        }
        job_t *job = start_poll(turn.poll, turn.item, &items);
        if (job != NULL) {
            job->poll_turn = turn;
            job->poll_items = items;
            return job;
        }
        job_t skipped = { .number = turn.poll, .poll_turn = turn, .poll_items = items };
        finish_poll(&skipped);
    }
    return NULL;
}

/* ---- host services ---- */

static int64_t services_unix_time(void)
{
    int64_t now = unix_now();
    return now >= HOST_CLOCK_MIN && now <= HOST_CLOCK_MAX ? now : 0;
}

static int32_t offset_at(int64_t unix_time)
{
    if (unix_time < HOST_TIME_MIN || unix_time > HOST_TIME_MAX) {
        return 0;
    }
    time_t    moment = (time_t)unix_time;
    struct tm local;
    if (localtime_r(&moment, &local) == NULL) {
        return 0;
    }
    return (int32_t)local.tm_gmtoff;
}

static int32_t services_offset(void)
{
    int64_t now = services_unix_time();
    return now != 0 ? offset_at(now) : 0;
}
static int64_t services_uptime(void)
{
    return monotonic_ms() - s_started_ms;
}
static uint32_t services_boot_id(void)
{
    return s_boot_id;
}

static void services_log(int level, const char *text, int length)
{
    static const char LEVELS[] = "EWID";
    /* HOST_LOG_ERROR is 1. */
    log_line(level >= HOST_LOG_ERROR && level <= HOST_LOG_DEBUG ? LEVELS[level - HOST_LOG_ERROR] : 'I', "app",
             "%.*s", length, text); /* as the device tags it: what --app and the page's filter match */
}

static void services_timer(int id, int32_t milliseconds)
{
    if (milliseconds <= 0) {
        cancel_due(DUE_TIMER, id);
    } else {
        set_due(DUE_TIMER, id, milliseconds);
    }
}

static bool services_dithers(void)
{
    return s_settings.dither != 0;
}

static bool services_poll_now(const char *app_name, int poll)
{
    (void)app_name;
    if (poll < 0 || poll >= s_manifest.poll_count) {
        return false;
    }
    if (poll_schedule_is_wanted(&s_poll_schedule, SIM_APP_ID, poll)) {
        return true;
    }
    enum { ACCEPTED_CALL_WINDOW_MS = 1000 };
    int64_t now_ms = monotonic_ms();
    int64_t since_ms = now_ms - s_poll_run_accepted_ms;
    if (since_ms < ACCEPTED_CALL_WINDOW_MS) {
        set_due(DUE_POLL, poll, ACCEPTED_CALL_WINDOW_MS - since_ms);
        poll_schedule_due_soon(&s_poll_schedule, SIM_APP_ID, poll);
    } else {
        s_poll_run_accepted_ms = now_ms;
        poll_schedule_want(&s_poll_schedule, SIM_APP_ID, poll);
    }
    return true;
}

static uint32_t manifest_poll_seconds(int poll)
{
    char pace[32];
    if (s_manifest.poll_every_key[poll][0] != '\0' &&
        setting_of(NULL, s_manifest.poll_every_key[poll], pace, sizeof pace)) {
        uint32_t chosen = poll_schedule_normalize_interval(app_manifest_interval_seconds(pace));
        if (chosen > 0) {
            return chosen;
        }
    }
    return s_manifest.poll_every_s[poll];
}

/* Host records stay outside the application's store and its quota. */
static void poll_override_path(char path[PATH_BYTES], const char *app_name, int poll)
{
    snprintf(path, PATH_BYTES, "%s/host/%s-poll-%d", s_options.state, app_name, poll);
}

static int32_t services_poll_interval(const char *app_name, int poll, uint32_t every_s)
{
    if (poll < 0 || poll >= s_manifest.poll_count || app_manifest_poll_is_manual(&s_manifest, poll) ||
        (every_s != 0 && (every_s < APP_POLL_EVERY_MIN_S || every_s > APP_POLL_EVERY_MAX_S))) {
        return HOST_ERR_ARGUMENT;
    }
    if (every_s == 0 || s_poll_override_s[poll] != every_s) {
        char path[PATH_BYTES], folder[PATH_BYTES];
        poll_override_path(path, app_name, poll);
        if (every_s == 0) {
            if (remove(path) != 0 && errno != ENOENT) {
                return HOST_ERR_FAILED;
            }
        } else {
            snprintf(folder, sizeof folder, "%s/host", s_options.state);
            make_folders(folder);
            FILE *file = fopen(path, "wb");
            if (file == NULL) {
                return HOST_ERR_FAILED;
            }
            bool written = fwrite(&every_s, sizeof every_s, 1, file) == 1;
            if (fclose(file) != 0 || !written) {
                return HOST_ERR_FAILED;
            }
        }
        s_poll_override_s[poll] = every_s;
    }
    uint32_t effective_s = every_s != 0 ? every_s : manifest_poll_seconds(poll);
    if (s_poll_every_s[poll] != effective_s) {
        s_poll_every_s[poll] = effective_s;
        bool changed = false;
        poll_schedule_set_interval(&s_poll_schedule, SIM_APP_ID, poll, effective_s, &changed);
        set_due(DUE_POLL, poll, (int64_t)effective_s * MS_PER_SECOND);
        poll_schedule_due_soon(&s_poll_schedule, SIM_APP_ID, poll);
    }
    return HOST_OK;
}

static void    settle_outcome(int status, bool is_interrupted, bool is_exchange_told);
static int32_t services_request(const char *app_name, const app_request_t *request)
{
    if (s_requests_waiting >= HOST_HTTP_PENDING_MAX) {
        /* As the device: a request there is no room for is a failure for recovery. */
        settle_outcome(HOST_FAILED_NO_MEMORY, false, false);
        return HOST_ERR_NO_SPACE;
    }
    char url[APP_URL_MAX + 1];
    if (!text_template_fill_url(request->url, setting_of, NULL, url, sizeof url) ||
        !app_manifest_allows_url(s_manifest_json, url, setting_of, NULL)) {
        log_line('W', "sim", "%s: a request to a host its manifest does not list", app_name);
        return HOST_ERR_ARGUMENT;
    }
    /* An exchange goes to a TCP address and an HTTP request to a URL, never the other way. */
    bool is_exchange = request->method == APP_REQUEST_TCP;
    if (!app_manifest_address_fits(url, is_exchange)) {
        return HOST_ERR_ARGUMENT;
    }
    job_t *job = calloc(1, sizeof *job);
    if (job == NULL) {
        return HOST_ERR_NO_SPACE;
    }
    job->number = request->tag;
    job->item = -1;
    job->method = is_exchange ? HOST_HTTP_GET : request->method;
    job->is_exchange = is_exchange;
    job->quiet_ms = request->quiet_ms;
    job->listen_ms = request->listen_ms;
    snprintf(job->url, sizeof job->url, "%s", url);
    job->header_count = request->header_count;
    memcpy(job->header_templates, request->headers,
           (size_t)request->header_count * sizeof job->header_templates[0]);
    if (request->body_length > 0) {
        job->body = malloc((size_t)request->body_length);
        if (job->body == NULL) {
            free_job(job);
            return HOST_ERR_NO_SPACE;
        }
        memcpy(job->body, request->body, (size_t)request->body_length);
        job->body_length = (size_t)request->body_length;
    }
    s_requests_waiting++;
    send_request(job);
    return HOST_OK;
}

static bool services_alarm(const char *app_name, int alarm, int64_t when, bool is_absolute)
{
    (void)app_name;
    s_alarm_every_s[alarm] = 0;
    s_alarm_at[alarm] = is_absolute ? when : 0;
    if (!is_absolute && when == 0) {
        cancel_due(DUE_ALARM, alarm);
        return true;
    }
    int64_t in_ms = is_absolute ? (when - unix_now()) * MS_PER_SECOND : when * MS_PER_SECOND;
    set_due(DUE_ALARM, alarm, in_ms);
    return true;
}

static bool services_alarm_every(const char *app_name, int alarm, int32_t every_s, int32_t first_in_s)
{
    (void)app_name;
    s_alarm_every_s[alarm] = every_s;
    s_alarm_at[alarm] = 0;
    s_alarm_due_uptime_ms[alarm] = services_uptime() + (int64_t)first_in_s * MS_PER_SECOND;
    set_due(DUE_ALARM, alarm, (int64_t)first_in_s * MS_PER_SECOND);
    return true;
}

static void services_header_status(const char *app_name, int side, int icon, const char *text)
{
    (void)app_name;
    if (header_set(&s_header_kept, SIM_APP_ID, side, icon, text)) {
        wm_invalidate(&s_wm, WM_CHANGED_BY_DATA);
    }
}

static const char *services_language(void)
{
    return s_settings.language;
}

/* ---- notifications ---- */

/* The firmware's own service (notifications.c) with the simulator's deadline. */

static bool notifications_wait_for_delivery(void)
{
    return s_wm.suspended;
}

static void set_notice_deadline(int64_t in_ms)
{
    set_due(DUE_NOTICE, 0, in_ms);
}

static void cancel_notice_deadline(void)
{
    cancel_due(DUE_NOTICE, 0);
}

static const notifications_host_t NOTIFICATIONS = {
    .wm = &s_wm,
    .is_delivering = notifications_wait_for_delivery,
    .set_deadline = set_notice_deadline,
    .cancel_deadline = cancel_notice_deadline,
};

static bool services_notify(const char *first, const char *second, const char *detail, int icon)
{
    /* As the firmware: the notification carries its application's title and timeout. */
    return notifications_post(first, second, detail, icon, s_manifest.title,
                              (int)s_manifest.notification_timeout_s);
}

static int32_t services_file_size(const char *app_name, const char *file)
{
    long size = app_store_file_size(s_options.apps, app_name, file);
    return size == APP_FILE_NOT_FOUND ? HOST_ERR_NOT_FOUND : size < 0 ? HOST_ERR_FAILED : (int32_t)size;
}

static int32_t services_file_read(const char *app_name, const char *file, int32_t offset, void *bytes,
                                  int32_t capacity)
{
    long read = app_store_read_file(s_options.apps, app_name, file, offset, bytes, (size_t)capacity);
    return read == APP_FILE_NOT_FOUND ? HOST_ERR_NOT_FOUND : read < 0 ? HOST_ERR_FAILED : (int32_t)read;
}

static int32_t services_file_write(const char *app_name, const char *file, int32_t offset, const void *bytes,
                                   int32_t length)
{
    switch (app_store_write_file(s_options.apps, app_name, file, offset, bytes, (size_t)length)) {
    case APP_WRITE_OK:
        return HOST_OK;
    case APP_WRITE_NO_SPACE:
        return HOST_ERR_NO_SPACE;
    case APP_WRITE_REFUSED:
        return HOST_ERR_ARGUMENT;
    default:
        return HOST_ERR_FAILED;
    }
}

/* ---- host settings: the device's table and rules, kept in memory and initialised from the options ---- */

static int32_t services_setting_get(const char *key, char *value, int32_t capacity)
{
    const appconf_field_t *field = appconf_application_field(key, strlen(key));
    if (field == NULL) {
        return HOST_ERR_NOT_FOUND;
    }
    if ((field->flags & APPCONF_SECRET) != 0) {
        return HOST_ERR_ARGUMENT;
    }
    char text[APPCONF_VALUE_MAX];
    appconf_format(&s_settings, field, text, sizeof text);
    size_t length = strlen(text);
    if (length > (size_t)capacity) {
        return HOST_ERR_NO_SPACE;
    }
    memcpy(value, text, length);
    return (int32_t)length;
}

static int32_t services_setting_range(const char *key, int32_t *value, int32_t *least, int32_t *most)
{
    const appconf_field_t *field = appconf_application_field(key, strlen(key));
    if (field == NULL) {
        return HOST_ERR_NOT_FOUND;
    }
    if (field->kind == APPCONF_TEXT) {
        return HOST_ERR_ARGUMENT;
    }
    *value = appconf_number(&s_settings, field);
    *least = field->least;
    *most = field->most;
    return HOST_OK;
}

/* What the simulator draws follows the store, as the device does: the
 * typeface, the language, the clock in the header. */
static int32_t services_setting_set(const char *key, const char *value)
{
    const appconf_field_t *field = appconf_application_field(key, strlen(key));
    appconf_t              wanted = s_settings;
    char                   problem[APPCONF_PROBLEM_MAX];
    if (field == NULL) {
        return HOST_ERR_NOT_FOUND;
    }
    if ((field->flags & APPCONF_OWN_WAY) != 0 || !appconf_put(&wanted, field, value) ||
        !appconf_validate(&wanted, problem, sizeof problem)) {
        return HOST_ERR_ARGUMENT;
    }
    s_settings = wanted;
    log_line('I', "sim", "setting %s = %s", key, value);
    gfx_font_use((gfx_family_t)s_settings.font);
    words_use(s_settings.language);
    s_options.clock = s_settings.header_clock != 0;
    if (strcmp(key, "tz") == 0) {
        /* The simulator's local time is the C library's: the zone is its. */
        setenv("TZ", s_settings.tz, 1);
        tzset();
    }
    wm_invalidate(&s_wm, WM_CHANGED_BY_DATA);
    return HOST_OK;
}

static int32_t services_time_set(int64_t unix_seconds)
{
    if (unix_seconds < HOST_CLOCK_MIN || unix_seconds > HOST_CLOCK_MAX) {
        return HOST_ERR_ARGUMENT;
    }
    if (s_settings.time_auto != 0) {
        return HOST_ERR_FAILED;
    }
    s_options.at = unix_seconds - s_forward_ms / MS_PER_SECOND;
    atomic_store(&s_clock_offset_s, s_options.at != 0 ? s_options.at - (int64_t)time(NULL) : 0);
    for (int alarm = 0; alarm < HOST_ALARM_COUNT; alarm++) {
        if (s_alarm_at[alarm] != 0) {
            int64_t left_s = s_alarm_at[alarm] - unix_seconds;
            set_due(DUE_ALARM, alarm, left_s > 0 ? left_s * MS_PER_SECOND : 0);
        }
    }
    s_time_changed = true;
    set_due(DUE_MINUTE, 0, (SECONDS_PER_MINUTE - unix_seconds % SECONDS_PER_MINUTE) * MS_PER_SECOND);
    wm_invalidate(&s_wm, WM_CHANGED_BY_DATA);
    return HOST_OK;
}

static const app_services_t SERVICES = {
    .system_setting_get = services_setting_get,
    .system_setting_set = services_setting_set,
    .system_setting_range = services_setting_range,
    .system_time_set = services_time_set,
    .unix_time = services_unix_time,
    .time_zone_offset = services_offset,
    .time_zone_offset_at = offset_at,
    .uptime_ms = services_uptime,
    .boot_id = services_boot_id,
    .log_write = services_log,
    .timer_set = services_timer,
    .kv_get = kv_get,
    .kv_set = kv_set,
    .unset_settings = unset_settings,
    .dithers = services_dithers,
    .poll_run = services_poll_now,
    .http_send = services_request,
    .poll_set_interval = services_poll_interval,
    .alarm_set = services_alarm,
    .alarm_set_every = services_alarm_every,
    .header_set_status = services_header_status,
    .language = services_language,
    .notification_post = services_notify,
    .file_size = services_file_size,
    .file_read = services_file_read,
    .file_write = services_file_write,
};

/* ---- menu: the application is its only row ---- */

static menu_entry_t s_menu_entry;
static scene_t     *s_menu;

/* ---- header ---- */

static void draw_header(gfx_t *surface, const scene_t *scene, void *context)
{
    (void)context;
    time_t       now = (time_t)services_unix_time();
    header_now_t header_now = {
        .network_ok = s_network_connected,
        .signal_bars = s_signal_bars,
        .time_known = now != 0,
        .shows_clock = s_options.clock,
        .scene_left = scene->header_left,
        .scene_right = scene->header_right,
    };
    if (now != 0) {
        header_now.time_known = localtime_r(&now, &header_now.local) != NULL;
    }
    char             when[HEADER_WHEN_MAX + 1];
    screens_header_t header = header_compose(&s_header_kept, &header_now, when, sizeof when);
    screens_header(surface, &header);
}

static void show(void)
{
    notifications_after_event();
    if (wm_pending_change(&s_wm) == WM_CLEAN) {
        return;
    }
    wm_draw(&s_wm, &s_screen);
    s_frames++;
    question_press_shown(&s_question_press, s_wm.current, services_uptime());
    wm_shown(&s_wm);
}

/* ---- loading and reloading ---- */

static void intent(int kind)
{
    if ((s_manifest.intents & (1u << kind)) == 0) {
        log_line('I', "sim", "%s: intent %d not asked for in the manifest", s_options.app, kind);
        return;
    }
    app_delivery_t delivery = { .kind = APP_DELIVERY_INTENT, .request = kind };
    deliver(&delivery);
}

/* An application that has not run here before, or ran as another version,
 * receives app_on_installed() or app_on_updated(), as on the device: what ran
 * last is kept in the state. */
typedef struct {
    char     path[PATH_BYTES];
    uint32_t id;
} seen_version_t;

static bool record_loaded_version(void *context)
{
    const seen_version_t *version = context;
    char                  incoming[PATH_BYTES + sizeof ".new"];
    snprintf(incoming, sizeof incoming, "%s.new", version->path);
    FILE *file = fopen(incoming, "wb");
    if (file == NULL) {
        return false;
    }
    bool written = fwrite(&version->id, sizeof version->id, 1, file) == 1;
    bool closed = fclose(file) == 0;
    if (!written || !closed || rename(incoming, version->path) != 0) {
        remove(incoming);
        return false;
    }
    return true;
}

static bool read_run_id(const char *path, uint32_t *seen)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        if (errno != ENOENT) {
            return false;
        }
        *seen = 0;
        return true;
    }
    uint32_t stored;
    bool     read = fread(&stored, sizeof stored, 1, file) == 1 && fgetc(file) == EOF && !ferror(file);
    if (fclose(file) != 0 || !read) {
        return false;
    }
    *seen = stored;
    return true;
}

static void notify_new_version(void)
{
    /* What the device calls the version: its module and its manifest. */
    uint32_t id = 2166136261u;
    char     path[PATH_BYTES];
    snprintf(path, sizeof path, "%s/%s/app.wasm", s_options.apps, s_options.app);
    FILE *file = fopen(path, "rb");
    for (int byte; file != NULL && (byte = fgetc(file)) != EOF;) {
        id = (id ^ (uint8_t)byte) * 16777619u;
    }
    if (file != NULL) {
        fclose(file);
    }
    for (const char *at = s_manifest_json; *at != '\0'; at++) {
        id = (id ^ (uint8_t)*at) * 16777619u;
    }
    snprintf(path, sizeof path, "%s/seen", s_options.state);
    uint32_t seen;
    if (!read_run_id(path, &seen)) {
        return;
    }
    if (seen == id) {
        return;
    }
    log_line('I', "sim", "%s: %s", s_options.app, seen != 0 ? "updated" : "installed");
    seen_version_t version = { .id = id };
    snprintf(version.path, sizeof version.path, "%s", path);
    app_delivery_t delivery = { .kind = seen != 0 ? APP_DELIVERY_UPDATED : APP_DELIVERY_INSTALLED,
                                .loaded = record_loaded_version,
                                .loaded_context = &version };
    deliver(&delivery);
}

/* The application unloaded, as by a restart of the device. */
static void unload_app(void)
{
    if (s_app_scene != NULL) {
        wm_close(&s_wm, s_app_scene);
        app_delivery_init(&s_delivery);
        app_scene_destroy(s_app_scene);
        s_app_scene = NULL;
        /* Nothing in the menu until a new one loads: a load that fails
         * leaves no row that opens the scene just freed. */
        s_menu = scene_menu(&s_menu_entry, 0);
    }
    reset_jobs();
}

static bool load_app(void)
{
    unload_app();
    free(s_manifest_json);
    s_manifest_json = app_store_read_manifest(s_options.apps, s_options.app);
    if (s_manifest_json == NULL) {
        log_line('E', "sim", "%s/%s/manifest.json cannot be read", s_options.apps, s_options.app);
        return false;
    }
    app_manifest_result_t parsed = app_manifest_parse(s_manifest_json, &s_manifest);
    if (parsed != APP_MANIFEST_OK) {
        log_line('E', "sim", "manifest.json: %s", app_manifest_result_text(parsed));
        return false;
    }
    s_manifest.id = 1;
    /* The menu shows the title in the device's language, as the host takes it. */
    char         *translated = app_store_read_translation(s_options.apps, s_options.app, s_settings.language);
    json_t       *words = json_parse(translated);
    const json_t *title = json_get(words, "title");
    if (json_is_string(title)) {
        snprintf(s_manifest.title, sizeof s_manifest.title, "%s", title->text);
    }
    json_free(words);
    free(translated);
    s_app_scene = app_scene_create(&s_manifest, s_options.apps, &SERVICES);
    if (s_app_scene == NULL) {
        log_line('E', "sim", "%s cannot be loaded", s_options.app);
        return false;
    }
    deadline_table_init(&s_deadlines);
    poll_schedule_init(&s_poll_schedule);
    s_poll_rounds = (poll_rounds_t){ 0 };
    s_poll_cooldown_until_ms = 0;
    s_failures = 0;
    s_recovery_ms = 0;
    s_network_generation = 0;
    s_poll_run_accepted_ms = monotonic_ms() - MS_PER_SECOND;
    memset(s_alarm_every_s, 0, sizeof s_alarm_every_s);
    memset(s_alarm_at, 0, sizeof s_alarm_at);
    memset(s_alarm_due_uptime_ms, 0, sizeof s_alarm_due_uptime_ms);
    s_time_changed = false;
    memset(&s_header_kept, 0, sizeof s_header_kept);
    for (int poll = 0; poll < s_manifest.poll_count; poll++) {
        char path[PATH_BYTES];
        poll_override_path(path, s_options.app, poll);
        FILE    *file = fopen(path, "rb");
        uint32_t kept_s = 0;
        if (file != NULL) {
            if (fread(&kept_s, sizeof kept_s, 1, file) != 1 || kept_s < APP_POLL_EVERY_MIN_S ||
                kept_s > APP_POLL_EVERY_MAX_S) {
                kept_s = 0;
            }
            fclose(file);
        }
        s_poll_override_s[poll] = kept_s;
        s_poll_every_s[poll] = kept_s != 0 ? kept_s : manifest_poll_seconds(poll);
        uint32_t first_ms;
        poll_schedule_add(&s_poll_schedule, SIM_APP_ID, poll, s_poll_every_s[poll],
                          app_manifest_poll_is_manual(&s_manifest, poll), &first_ms);
        if (!app_manifest_poll_is_manual(&s_manifest, poll)) {
            set_due(DUE_POLL, poll, FIRST_POLLS_MS + first_ms);
        }
    }
    set_due(DUE_MINUTE, 0, (SECONDS_PER_MINUTE - unix_now() % SECONDS_PER_MINUTE) * MS_PER_SECOND);
    log_line('I', "sim", "%s %s loaded", s_manifest.name, s_manifest.version);
    /* As after a restart of the device: app_on_installed() or app_on_updated(), then
     * HOST_INTENT_STARTED, then the screen. */
    notify_new_version();
    intent(HOST_INTENT_STARTED);
    s_menu_entry = (menu_entry_t){ .title = s_manifest.title,
                                   .icon = s_manifest.has_icon ? s_manifest.icon : NULL,
                                   .scene = s_app_scene,
                                   .name = s_manifest.name };
    s_menu = scene_menu(&s_menu_entry, 1);
    wm_open_from_home(&s_wm, s_app_scene);
    return true;
}

static void answer_due(const deadline_id_t *id)
{
    switch ((due_kind_t)id->kind) {
    case DUE_TIMER:
        wm_timer(&s_wm, id->number);
        break;
    case DUE_ALARM: {
        s_alarm_at[id->number] = 0;
        if (s_alarm_every_s[id->number] > 0) {
            int64_t every_ms = (int64_t)s_alarm_every_s[id->number] * MS_PER_SECOND;
            int64_t now_ms = services_uptime();
            int64_t next_ms = s_alarm_due_uptime_ms[id->number] + every_ms;
            if (next_ms <= now_ms || next_ms > now_ms + every_ms) {
                next_ms = now_ms + every_ms;
            }
            s_alarm_due_uptime_ms[id->number] = next_ms;
            set_due(DUE_ALARM, id->number, next_ms - now_ms);
        }
        app_delivery_t delivery = { .kind = APP_DELIVERY_ALARM, .request = id->number };
        deliver(&delivery);
        break;
    }
    case DUE_POLL:
        poll_schedule_want(&s_poll_schedule, SIM_APP_ID, id->number);
        break;
    case DUE_MINUTE:
        wm_invalidate(&s_wm, WM_CHANGED_BY_DATA);
        set_due(DUE_MINUTE, 0, SECONDS_PER_MINUTE * MS_PER_SECOND);
        break;
    case DUE_START:
        load_app();
        break;
    case DUE_NOTICE:
        notifications_time_out();
        break;
    }
}

/* ---- the start after the battery ran empty ----
 *
 * As firmware/main/main.c: after a brownout reset the notice of low_battery.c is shown before
 * the application starts, and the start goes on at a press or after LOW_BATTERY_WAIT_MS. */

static int s_reset_reason = 3; /* esp_reset_reason_t of the last start: 3, a software restart */

static scene_reaction_t battery_button(scene_t *scene, scene_button_t button, scene_press_t press)
{
    (void)scene;
    (void)button;
    if (press == SCENE_PRESS_SHORT || press == SCENE_PRESS_LONG) {
        set_due(DUE_START, 0, 0);
    }
    return (scene_reaction_t){ SCENE_IGNORED, NULL };
}

static void battery_draw(scene_t *scene, gfx_t *surface)
{
    (void)scene;
    const notice_t notice = low_battery_notice();
    notice_draw(surface, &notice);
}

static const scene_ops_t BATTERY_OPS = { .button = battery_button, .draw = battery_draw };
static scene_t           s_battery_scene = { .ops = &BATTERY_OPS, .fullscreen = true };

/* A start after a reset of `reason`, the application unloaded first. */
static void start_after(int reason)
{
    s_reset_reason = reason;
    if (!low_battery_ran_empty(reason)) {
        load_app();
        return;
    }
    log_line('W', "sim", "brownout reset: the battery ran empty");
    unload_app();
    wm_open_from_home(&s_wm, &s_battery_scene);
    set_due(DUE_START, 0, LOW_BATTERY_WAIT_MS);
}

/* ---- development API ---- */

typedef struct {
    char   method[8];
    char   path[PATH_BYTES];
    char   query[PATH_BYTES];
    char  *body;
    size_t body_length;
} request_t;

static void send_all(int socket_fd, const void *bytes, size_t length)
{
    const char *at = bytes;
    while (length > 0) {
        ssize_t sent = send(socket_fd, at, length, 0);
        if (sent <= 0) {
            return;
        }
        at += sent;
        length -= (size_t)sent;
    }
}

static void answer(int socket_fd, int status, const char *type, const char *extra_headers, const void *body,
                   size_t length)
{
    char head[1024];
    int  head_length = snprintf(head, sizeof head,
                                "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                                "Access-Control-Allow-Origin: *\r\n"
                                "Access-Control-Expose-Headers: X-Frame, X-Pending, X-Log-End, X-Log-Boot\r\n"
                                "%sConnection: close\r\n\r\n",
                                status, status == 200 ? "OK" : "Error", type, length,
                                extra_headers != NULL ? extra_headers : "");
    send_all(socket_fd, head, (size_t)head_length);
    send_all(socket_fd, body, length);
}

static void answer_text(int socket_fd, int status, const char *text)
{
    answer(socket_fd, status, "text/plain; charset=utf-8", NULL, text, strlen(text));
}

static bool query_value(const request_t *request, const char *key, char *value, size_t size)
{
    size_t key_length = strlen(key);
    for (const char *at = request->query; *at != '\0';) {
        const char *end = strchr(at, '&');
        size_t      length = end != NULL ? (size_t)(end - at) : strlen(at);
        if (length > key_length && strncmp(at, key, key_length) == 0 && at[key_length] == '=') {
            size_t out = 0;
            for (size_t i = key_length + 1; i < length && out + 1 < size; i++) {
                if (at[i] == '%' && i + 2 < length) {
                    char hex[3] = { at[i + 1], at[i + 2], '\0' };
                    value[out++] = (char)strtol(hex, NULL, 16);
                    i += 2;
                } else {
                    value[out++] = at[i] == '+' ? ' ' : at[i];
                }
            }
            value[out] = '\0';
            return true;
        }
        at = end != NULL ? end + 1 : at + length;
    }
    return false;
}

static void put_u32(uint8_t *bytes, uint32_t value)
{
    for (int i = 0; i < 4; i++) {
        bytes[i] = (uint8_t)(value >> (BITS_PER_BYTE * i));
    }
}

/* The frame as the device gives it: a 1-bit BMP, ink and paper, rows from the bottom. */
static void answer_screen(int socket_fd)
{
    enum { HEADER = 62, ROW = (SCREEN_WIDTH / 8 + 3) / 4 * 4 };
    static uint8_t bmp[HEADER + ROW * SCREEN_HEIGHT];
    memset(bmp, 0, HEADER);
    bmp[0] = 'B';
    bmp[1] = 'M';
    put_u32(bmp + 2, sizeof bmp);
    put_u32(bmp + 10, HEADER);
    put_u32(bmp + 14, 40);
    put_u32(bmp + 18, SCREEN_WIDTH);
    put_u32(bmp + 22, SCREEN_HEIGHT);
    bmp[26] = 1;
    bmp[28] = 1;
    put_u32(bmp + 34, ROW * SCREEN_HEIGHT);
    put_u32(bmp + 46, 2);
    put_u32(bmp + 54, 0x00141413);
    put_u32(bmp + 58, 0x00E9E7E1);
    for (int row = 0; row < SCREEN_HEIGHT; row++) {
        memcpy(bmp + HEADER + (size_t)(SCREEN_HEIGHT - 1 - row) * ROW, s_bits + row * (SCREEN_WIDTH / 8),
               SCREEN_WIDTH / 8);
    }
    char headers[64];
    snprintf(headers, sizeof headers, "X-Frame: %u\r\nX-Pending: 0\r\n", s_frames);
    answer(socket_fd, 200, "image/bmp", headers, bmp, sizeof bmp);
}

static void answer_log(int socket_fd, const request_t *request)
{
    char     since_text[24];
    uint64_t kept_from = s_log_written - s_log_length;
    size_t   from = 0;
    if (query_value(request, "since", since_text, sizeof since_text)) {
        uint64_t since = strtoull(since_text, NULL, 10);
        from = since <= kept_from ? 0 : since >= s_log_written ? s_log_length : (size_t)(since - kept_from);
    }
    char headers[80];
    snprintf(headers, sizeof headers, "X-Log-End: %llu\r\nX-Log-Boot: %lu\r\n",
             (unsigned long long)s_log_written, (unsigned long)s_boot_id);
    answer(socket_fd, 200, "text/plain; charset=utf-8", headers, s_log + from, s_log_length - from);
}

static void answer_status(int socket_fd)
{
    json_t *json = json_new_object();
    json_add_string(json, "name", "Simulator");
    json_add_string(json, "firmware", "simulator");
    json_add_string(json, "slot", "simulator");
    json_add_bool(json, "on_probation", false);
    json_add_string(json, "wifi", "online");
    json_add_string(json, "app", s_options.app);
    json_add_number(json, "uptime_s", services_uptime() / MS_PER_SECOND);
    json_add_number(json, "reset_reason", s_reset_reason);
    json_add_bool(json, "in_background", s_app_scene != NULL && s_wm.current != s_app_scene);
    char *text = json_print(json);
    json_free(json);
    answer(socket_fd, 200, "application/json", NULL, text, strlen(text));
    free(text);
}

static const scene_button_t BUTTONS[] = { SCENE_BUTTON_UP, SCENE_BUTTON_OK, SCENE_BUTTON_DOWN,
                                          SCENE_BUTTON_BACK };

static void button_event(scene_button_t role, scene_press_t action)
{
    back_switch_t back = back_switch_press(&s_back_switch, role, action, false);
    if (back == BACK_SWITCH_SWALLOW) {
        return;
    }
    if (back == BACK_SWITCH_LONG_BACK) {
        action = SCENE_PRESS_LONG;
    }
    bool going_home = role == SCENE_BUTTON_BACK && action == SCENE_PRESS_LONG;
    if (!going_home &&
        !question_press_accepts(&s_question_press, s_wm.current, role, action, services_uptime())) {
        return;
    }
    notifications_record_going_home(going_home);
    wm_button(&s_wm, role, action);
    notifications_record_going_home(false);
}

static void press(int button, bool is_long)
{
    notifications_record_press();
    scene_button_t role = BUTTONS[button];
    button_event(role, SCENE_PRESS_DOWN);
    show();
    if (is_long) {
        button_event(role, SCENE_PRESS_LONG);
        button_event(role, SCENE_PRESS_UP);
    } else {
        button_event(role, SCENE_PRESS_UP);
        button_event(role, SCENE_PRESS_SHORT);
    }
}

/* The page of the tools (tools/cli: its screen, buttons and log), made into page.inc by the
 * Makefile: what `perinkpheral serve` shows, here at the simulator's own address. */
static const unsigned char PAGE[] = {
#include "page.inc"
};

static void answer_page(int socket_fd)
{
    /* No application to build and run from here: the Run button stays hidden. */
    static const char PLACE[] = "{{app_json}}";
    const char       *page = (const char *)PAGE;
    size_t            length = sizeof PAGE;
    const char       *at = memmem(page, length, PLACE, sizeof PLACE - 1);
    char             *body = allocate(length + 2);
    size_t            before = at != NULL ? (size_t)(at - page) : length;
    memcpy(body, page, before);
    size_t written = before;
    if (at != NULL) {
        body[written++] = '"';
        body[written++] = '"';
        size_t after = length - before - (sizeof PLACE - 1);
        memcpy(body + written, at + sizeof PLACE - 1, after);
        written += after;
    }
    answer(socket_fd, 200, "text/html; charset=utf-8", "Cache-Control: no-store\r\n", body, written);
    free(body);
}

static void answer_page_route(int socket_fd, const request_t *request)
{
    (void)request;
    answer_page(socket_fd);
}

static void answer_status_route(int socket_fd, const request_t *request)
{
    (void)request;
    answer_status(socket_fd);
}

static void answer_log_route(int socket_fd, const request_t *request)
{
    answer_log(socket_fd, request);
}

static void answer_screen_route(int socket_fd, const request_t *request)
{
    (void)request;
    show();
    answer_screen(socket_fd);
}

static void answer_button(int socket_fd, const request_t *request)
{
    char value[PATH_BYTES], name[PATH_BYTES];
    int  button = query_value(request, "button", value, sizeof value) ? atoi(value) : 0;
    bool is_long = query_value(request, "press", name, sizeof name) && strcmp(name, "long") == 0;
    if (button < 1 || button > 4) {
        answer_text(socket_fd, 400, "button=1..4&press=short|long");
        return;
    }
    press(button - 1, is_long);
    answer_text(socket_fd, 200, "pressed");
}

static void answer_open(int socket_fd, const request_t *request)
{
    (void)request;
    if (s_app_scene != NULL) {
        wm_open_from_home(&s_wm, s_app_scene);
    }
    answer_text(socket_fd, 200, "opened");
}

static void answer_background(int socket_fd, const request_t *request)
{
    (void)request;
    /* The user went to the menu: the application leaves the screen and
     * is loaded from now on only for what comes to it. */
    press(3, true);
    answer_text(socket_fd, 200, "in the background");
}

static void answer_upload(int socket_fd, const request_t *request)
{
    char value[PATH_BYTES], name[PATH_BYTES];
    if (!query_value(request, "name", name, sizeof name) ||
        !query_value(request, "file", value, sizeof value) || strcmp(name, s_options.app) != 0 ||
        strchr(value, '/') != NULL || value[0] == '.') {
        answer_text(socket_fd, 400, "name=<the simulated application>&file=<file>");
        return;
    }
    char folder[PATH_BYTES], file_path[PATH_BYTES * 2];
    snprintf(folder, sizeof folder, "%s/%s", s_options.apps, name);
    make_folders(folder);
    snprintf(file_path, sizeof file_path, "%s/%s", folder, value);
    if (strcmp(value, "app.wasm") == 0 && !app_store_prune_translations(s_options.apps, name)) {
        answer_text(socket_fd, 500, "translations could not be removed");
        return;
    }
    FILE *file = fopen(file_path, "wb");
    bool  is_written = file != NULL &&
                       fwrite(request->body, 1, request->body_length, file) == request->body_length;
    if (file != NULL) {
        fclose(file);
    }
    answer_text(socket_fd, is_written ? 200 : 500, is_written ? "stored" : "not stored");
}

static void answer_restart(int socket_fd, const request_t *request)
{
    (void)request;
    answer_text(socket_fd, 200, "restarting");
    start_after(3);
}

/* The battery runs empty: under the radio's load the LDO's output falls below the brownout
 * threshold and the chip restarts with a brownout reset. */
static void answer_brownout(int socket_fd, const request_t *request)
{
    (void)request;
    answer_text(socket_fd, 200, "brownout");
    start_after(LOW_BATTERY_BROWNOUT_RESET);
}

#define SIM_SIGNAL_MIN_DBM (-127) /* the least RSSI a driver reports */

/* The signal of the access point, in dBm, as the device reads it while online: the header's
 * bars follow it through the firmware's hysteresis. */
static void answer_signal(int socket_fd, const request_t *request)
{
    char  value[16];
    char *end = NULL;
    long  rssi = query_value(request, "rssi", value, sizeof value) ? strtol(value, &end, 10) : 0;
    if (end == NULL || end == value || *end != '\0' || rssi > 0 || rssi < SIM_SIGNAL_MIN_DBM) {
        answer_text(socket_fd, 400, "rssi=<dBm>, -127 to 0");
        return;
    }
    bool is_changed = false;
    if (s_network_connected) {
        int bars = signal_bars_next(s_signal_bars, (int)rssi);
        /* None shown counts as three, as in header_compose(). */
        int shown = s_signal_bars == SIGNAL_BARS_NONE ? SIGNAL_BARS_FULL : s_signal_bars;
        is_changed = bars != shown;
        s_signal_bars = bars;
        if (is_changed) {
            wm_invalidate(&s_wm, WM_CHANGED_BY_DATA);
        }
    }
    answer_text(socket_fd, 200, is_changed ? "changed" : "kept");
}

static void answer_kv(int socket_fd, const request_t *request)
{
    char name[PATH_BYTES];
    if (!query_value(request, "key", name, sizeof name)) {
        answer_text(socket_fd, 400, "app=<name>&key=<key>, the value as the body");
        return;
    }
    int32_t stored = request->body_length > 0
                         ? kv_store(s_options.app, name, request->body, (int32_t)request->body_length, true)
                         : kv_store(s_options.app, name, "", 0, true);
    app_delivery_t settings = { .kind = APP_DELIVERY_SETTINGS };
    deliver(&settings);
    for (int poll = 0; poll < s_manifest.poll_count; poll++) {
        if (s_poll_override_s[poll] == 0) {
            s_poll_every_s[poll] = manifest_poll_seconds(poll);
        }
        if (!app_manifest_poll_is_manual(&s_manifest, poll)) {
            bool changed = false;
            poll_schedule_set_interval(&s_poll_schedule, SIM_APP_ID, poll, s_poll_every_s[poll], &changed);
        }
    }
    s_failures = 0;
    s_recovery_ms = 0;
    poll_schedule_want_of(&s_poll_schedule, SIM_APP_ID);
    answer_text(socket_fd, stored == HOST_OK ? 200 : 400, stored == HOST_OK ? "stored" : "refused");
}

static void answer_intent(int socket_fd, const request_t *request)
{
    char name[PATH_BYTES];
    query_value(request, "kind", name, sizeof name);
    int kind = strcmp(name, "started") == 0        ? HOST_INTENT_STARTED
               : strcmp(name, "time_changed") == 0 ? HOST_INTENT_TIME_CHANGED
               : strcmp(name, "network_up") == 0   ? HOST_INTENT_NETWORK_UP
                                                   : 0;
    if (kind == HOST_INTENT_NETWORK_UP) {
        s_network_generation++;
        s_network_connected = true;
        wm_invalidate(&s_wm, WM_CHANGED_BY_DATA);
        poll_schedule_network_is_back(&s_poll_schedule);
    }
    bool is_installed = strcmp(name, "installed") == 0, is_updated = strcmp(name, "updated") == 0;
    if (is_installed || is_updated) {
        app_delivery_t delivery = { .kind = is_installed ? APP_DELIVERY_INSTALLED : APP_DELIVERY_UPDATED };
        deliver(&delivery);
        answer_text(socket_fd, 200, "told");
        return;
    }
    if (kind == 0) {
        answer_text(socket_fd, 400, "kind=started|time_changed|network_up|installed|updated");
        return;
    }
    intent(kind);
    answer_text(socket_fd, 200, "told");
}

static void answer_alarm(int socket_fd, const request_t *request)
{
    char value[PATH_BYTES];
    int  alarm = query_value(request, "id", value, sizeof value) ? atoi(value) : -1;
    if (alarm < 0 || alarm >= HOST_ALARM_COUNT) {
        answer_text(socket_fd, 400, "id=0..3");
        return;
    }
    deadline_id_t id = { .kind = DUE_ALARM, .owner = 0, .number = alarm };
    answer_due(&id);
    answer_text(socket_fd, 200, "rang");
}

static void answer_forward(int socket_fd, const request_t *request)
{
    char  value[PATH_BYTES];
    char *end = NULL;
    bool  supplied = query_value(request, "seconds", value, sizeof value);
    errno = 0;
    long seconds = supplied ? strtol(value, &end, 10) : 0;
    if (!supplied || value[0] < '0' || value[0] > '9' || end == NULL || *end != '\0' || errno != 0 ||
        seconds <= 0 || seconds > INT32_MAX || s_forward_ms > INT64_MAX - (int64_t)seconds * MS_PER_SECOND) {
        answer_text(socket_fd, 400, "seconds=N");
        return;
    }
    s_forward_ms += (int64_t)seconds * MS_PER_SECOND;
    log_line('I', "sim", "the clock moved %ld s on", seconds);
    answer_text(socket_fd, 200, "moved");
}

/* What the development API answers: the device's routes the tools use, and
 * the simulator's own. */
typedef enum { SIM_ANY, SIM_POST, SIM_NOT_POST } sim_method_t;

static const struct {
    sim_method_t method;
    const char  *path;
    void (*answer)(int socket_fd, const request_t *request);
} ROUTES[] = {
    { SIM_NOT_POST, "/", answer_page_route },         { SIM_ANY, "/api/status", answer_status_route },
    { SIM_ANY, "/api/log", answer_log_route },        { SIM_ANY, "/api/screen", answer_screen_route },
    { SIM_POST, "/api/dev/button", answer_button },   { SIM_POST, "/api/dev/open", answer_open },
    { SIM_POST, "/api/sim/foreground", answer_open }, { SIM_POST, "/api/sim/background", answer_background },
    { SIM_POST, "/api/dev/app", answer_upload },      { SIM_POST, "/api/dev/run", answer_restart },
    { SIM_POST, "/api/dev/restart", answer_restart }, { SIM_POST, "/api/dev/kv", answer_kv },
    { SIM_POST, "/api/sim/intent", answer_intent },   { SIM_POST, "/api/sim/alarm", answer_alarm },
    { SIM_POST, "/api/sim/forward", answer_forward }, { SIM_POST, "/api/sim/brownout", answer_brownout },
    { SIM_POST, "/api/sim/signal", answer_signal },
};

static void handle(int socket_fd, const request_t *request)
{
    bool is_post = strcmp(request->method, "POST") == 0;
    for (size_t i = 0; i < sizeof ROUTES / sizeof ROUTES[0]; i++) {
        bool method_fits = ROUTES[i].method == SIM_ANY || (ROUTES[i].method == SIM_POST) == is_post;
        if (method_fits && strcmp(request->path, ROUTES[i].path) == 0) {
            ROUTES[i].answer(socket_fd, request);
            return;
        }
    }
    answer_text(socket_fd, 404, "not here");
}

/* A connection that says nothing this long after it was made is one a browser opened ahead of a
 * request it may never make: it is closed, and the browser opens another when it has one. */
#define IDLE_CONNECTION_MS 250
/* A request that stops halfway is given up after this. */
#define REQUEST_STALL_S    5

/* One request on one connection: the device's server answers so, and closes. The simulator
 * serves one connection at a time on its only thread, so none may keep it waiting. */
static void serve(int listening)
{
    int connection = accept(listening, NULL, NULL);
    if (connection < 0) {
        return;
    }
    struct pollfd first = { .fd = connection, .events = POLLIN };
    if (poll(&first, 1, IDLE_CONNECTION_MS) <= 0) {
        close(connection);
        return;
    }
    struct timeval stall = { .tv_sec = REQUEST_STALL_S };
    setsockopt(connection, SOL_SOCKET, SO_RCVTIMEO, &stall, sizeof stall);
    setsockopt(connection, SOL_SOCKET, SO_SNDTIMEO, &stall, sizeof stall);
    static char head[REQUEST_HEAD_MAX + 1];
    size_t      have = 0;
    char       *end = NULL;
    while (end == NULL && have < REQUEST_HEAD_MAX) {
        ssize_t got = recv(connection, head + have, REQUEST_HEAD_MAX - have, 0);
        if (got <= 0) {
            close(connection);
            return;
        }
        have += (size_t)got;
        head[have] = '\0';
        end = strstr(head, "\r\n\r\n");
    }
    if (end == NULL) {
        close(connection);
        return;
    }
    request_t request = { 0 };
    char      target[PATH_BYTES * 2] = "";
    sscanf(head, "%7s %2047s", request.method, target);
    char *question = strchr(target, '?');
    if (question != NULL) {
        *question = '\0';
        snprintf(request.query, sizeof request.query, "%s", question + 1);
    }
    snprintf(request.path, sizeof request.path, "%s", target);
    size_t      declared = 0;
    const char *length = strcasestr(head, "\r\nContent-Length:");
    if (length != NULL && length < end) {
        declared = strtoul(length + strlen("\r\nContent-Length:"), NULL, 10);
    }
    if (declared > REQUEST_BODY_MAX) {
        answer_text(connection, 413, "too large");
        close(connection);
        return;
    }
    size_t already = have - (size_t)(end + 4 - head);
    request.body = allocate(declared + 1);
    memcpy(request.body, end + 4, already < declared ? already : declared);
    request.body_length = already < declared ? already : declared;
    while (request.body_length < declared) {
        ssize_t got = recv(connection, request.body + request.body_length, declared - request.body_length, 0);
        if (got <= 0) {
            break;
        }
        request.body_length += (size_t)got;
    }
    request.body[request.body_length] = '\0';
    handle(connection, &request);
    free(request.body);
    close(connection);
}

/* ---- start ---- */

static void load_glyphs(void)
{
    DIR           *directory = s_options.glyphs != NULL ? opendir(s_options.glyphs) : NULL;
    struct dirent *entry;
    while (directory != NULL && (entry = readdir(directory)) != NULL) {
        size_t name_length = strlen(entry->d_name);
        if (name_length < 7 || strcmp(entry->d_name + name_length - 7, ".glyphs") != 0) {
            continue;
        }
        char path[PATH_BYTES];
        snprintf(path, sizeof path, "%s/%s", s_options.glyphs, entry->d_name);
        FILE *file = fopen(path, "rb");
        if (file == NULL) {
            continue;
        }
        fseek(file, 0, SEEK_END);
        long size = ftell(file);
        fseek(file, 0, SEEK_SET);
        /* Kept for the simulator's lifetime: the fonts point into it. malloc's alignment exceeds the 4 bytes a pack needs. */
        void *pack = malloc((size_t)size);
        if (pack == NULL) {
            fclose(file);
            continue;
        }
        size_t read = fread(pack, 1, (size_t)size, file);
        fclose(file);
        if (gfx_pack_add(pack, read)) {
            log_line('I', "sim", "glyph pack %s", entry->d_name);
        }
    }
    if (directory != NULL) {
        closedir(directory);
    }
}

static bool load_mocks(void)
{
    if (s_options.mocks == NULL) {
        return true;
    }
    FILE *file = fopen(s_options.mocks, "rb");
    if (file == NULL) {
        log_line('E', "sim", "mocks %s cannot be read: %s", s_options.mocks, strerror(errno));
        return false;
    }
    long size = -1;
    if (fseek(file, 0, SEEK_END) == 0) {
        size = ftell(file);
    }
    if (size < 0 || (uintmax_t)size >= SIZE_MAX || fseek(file, 0, SEEK_SET) != 0) {
        log_line('E', "sim", "mocks %s cannot be read", s_options.mocks);
        fclose(file);
        return false;
    }
    char *text = calloc(1, (size_t)size + 1);
    if (text == NULL) {
        log_line('E', "sim", "mocks %s cannot be read: out of memory", s_options.mocks);
        fclose(file);
        return false;
    }
    size_t read = fread(text, 1, (size_t)size, file);
    bool   is_read = read == (size_t)size && !ferror(file);
    fclose(file);
    if (!is_read) {
        log_line('E', "sim", "mocks %s cannot be read completely", s_options.mocks);
        free(text);
        return false;
    }
    s_mocks = memchr(text, '\0', read) == NULL ? json_parse(text) : NULL;
    free(text);
    if (!json_is_object(s_mocks)) {
        log_line('E', "sim", "%s is not a JSON object of address: answer", s_options.mocks);
        json_free(s_mocks);
        s_mocks = NULL;
        return false;
    }
    const char *slash = strrchr(s_options.mocks, '/');
    snprintf(s_mocks_folder, sizeof s_mocks_folder, "%.*s",
             slash != NULL ? (int)(slash - s_options.mocks + 1) : 0, s_options.mocks);
    const json_t *mock;
    json_for_each(mock, s_mocks)
    {
        if (!json_is_object(mock)) {
            log_line('E', "sim", "mocks %s: the answer for %s is not a JSON object", s_options.mocks,
                     mock->name);
            goto invalid;
        }
        const json_t *fixture = json_get(mock, "file");
        if (fixture != NULL) {
            char path[PATH_BYTES];
            if (!json_is_string(fixture) ||
                snprintf(path, sizeof path, "%s%s", fixture->text[0] == '/' ? "" : s_mocks_folder,
                         fixture->text) >= (int)sizeof path) {
                log_line('E', "sim", "mock %s: invalid file path", mock->name);
                goto invalid;
            }
            FILE       *input = fopen(path, "rb");
            struct stat found;
            bool readable = input != NULL && fstat(fileno(input), &found) == 0 && S_ISREG(found.st_mode);
            if (input != NULL) {
                fclose(input);
            }
            if (!readable) {
                log_line('E', "sim", "mock file %s cannot be read", path);
                goto invalid;
            }
        }
    }
    log_line('I', "sim", "%d mocked addresses from %s", json_count(s_mocks), s_options.mocks);
    return true;
invalid:
    json_free(s_mocks);
    s_mocks = NULL;
    return false;
}

static void usage(void)
{
    fprintf(stderr, "perinkpheral-sim --apps <folder> --app <name> --state <folder> [--port 8401]\n"
                    "                 [--language en] [--font departure|jersey] [--glyphs <folder>]\n"
                    "                 [--mocks <file.json>] [--clock] [--at <unix time>]\n"
                    "                 [--fetcher-port <port>] [--port-file <file>]\n");
    exit(2);
}

/* Writes the port under another name and renames it, so a reader never sees a partial number. */
static bool write_port_file(void)
{
    char scratch[PATH_BYTES];
    if (snprintf(scratch, sizeof scratch, "%s.part", s_options.port_file) >= (int)sizeof scratch) {
        errno = ENAMETOOLONG;
        return false;
    }
    FILE *file = fopen(scratch, "w");
    if (file == NULL) {
        return false;
    }
    bool is_written = fprintf(file, "%d\n", s_options.port) > 0;
    is_written = fclose(file) == 0 && is_written;
    return is_written && rename(scratch, s_options.port_file) == 0;
}

static volatile sig_atomic_t s_is_stopping;

static void on_stop(int signal_number)
{
    (void)signal_number;
    s_is_stopping = 1;
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        const char *next = i + 1 < argc ? argv[i + 1] : NULL;
        if (strcmp(argv[i], "--apps") == 0 && next) {
            s_options.apps = argv[++i];
        } else if (strcmp(argv[i], "--app") == 0 && next) {
            s_options.app = argv[++i];
        } else if (strcmp(argv[i], "--state") == 0 && next) {
            s_options.state = argv[++i];
        } else if (strcmp(argv[i], "--port") == 0 && next) {
            s_options.port = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--port-file") == 0 && next) {
            s_options.port_file = argv[++i];
        } else if (strcmp(argv[i], "--language") == 0 && next) {
            s_options.language = argv[++i];
        } else if (strcmp(argv[i], "--glyphs") == 0 && next) {
            s_options.glyphs = argv[++i];
        } else if (strcmp(argv[i], "--mocks") == 0 && next) {
            s_options.mocks = argv[++i];
        } else if (strcmp(argv[i], "--font") == 0 && next) {
            s_options.jersey = strcmp(argv[++i], "jersey") == 0;
        } else if (strcmp(argv[i], "--clock") == 0) {
            s_options.clock = true;
        } else if (strcmp(argv[i], "--at") == 0 && next) {
            s_options.at = atoll(argv[++i]);
        } else if (strcmp(argv[i], "--fetcher-port") == 0 && next) {
            s_options.fetcher_port = atoi(argv[++i]);
        } else {
            usage();
        }
    }
    if (s_options.apps == NULL || s_options.app == NULL || s_options.state == NULL) {
        usage();
    }
    atomic_store(&s_clock_offset_s, s_options.at != 0 ? s_options.at - (int64_t)time(NULL) : 0);
    /* Store paths must be as short as the device's ("/apps/<name>/<file>"): the applications folder becomes the working directory, so the other folders are made absolute first. */
    static char state[PATH_BYTES], mocks[PATH_BYTES], glyphs[PATH_BYTES], port_file[PATH_BYTES];
    if (realpath(s_options.state, state) == NULL) {
        mkdir(s_options.state, 0755);
        if (realpath(s_options.state, state) == NULL) {
            fprintf(stderr, "%s: %s\n", s_options.state, strerror(errno));
            return 1;
        }
    }
    s_options.state = state;
    if (s_options.mocks != NULL) {
        if (realpath(s_options.mocks, mocks) == NULL) {
            fprintf(stderr, "mocks %s cannot be read: %s\n", s_options.mocks, strerror(errno));
            return 1;
        }
        s_options.mocks = mocks;
    }
    if (s_options.glyphs != NULL && realpath(s_options.glyphs, glyphs) != NULL) {
        s_options.glyphs = glyphs;
    }
    if (s_options.port_file != NULL && s_options.port_file[0] != '/') {
        if (getcwd(port_file, sizeof port_file) == NULL ||
            strlen(port_file) + strlen(s_options.port_file) + 2 > sizeof port_file) {
            fprintf(stderr, "%s: the path is too long\n", s_options.port_file);
            return 1;
        }
        strcat(port_file, "/");
        strcat(port_file, s_options.port_file);
        s_options.port_file = port_file;
    }
    if (chdir(s_options.apps) != 0) {
        fprintf(stderr, "%s: %s\n", s_options.apps, strerror(errno));
        return 1;
    }
    s_options.apps = ".";
    signal(SIGPIPE, SIG_IGN);
    /* Stopped, the application is unloaded as on a restart of the device:
     * app_on_terminate() saves what it has. */
    signal(SIGINT, on_stop);
    signal(SIGTERM, on_stop);
    s_log = allocate(LOG_KEPT_BYTES);
    s_started_ms = monotonic_ms();
    srand((unsigned)time(NULL));
    s_boot_id = (uint32_t)rand() | 1u;
    appconf_defaults(&s_settings, "0000");
    s_settings.font = s_options.jersey ? GFX_FAMILY_JERSEY : GFX_FAMILY_DEPARTURE_MONO;
    s_settings.header_clock = s_options.clock ? 1 : 0;
    snprintf(s_settings.language, sizeof s_settings.language, "%s", s_options.language);
    /* The zone is the computer's until Settings sets another: as TZ names
     * it, or - with no TZ - as the offset it has now, in the POSIX form the
     * device keeps ("<+0300>-3"), which then becomes TZ, so that what the
     * store says and what the clock does are one. */
    const char *zone = getenv("TZ");
    if (zone != NULL && zone[0] != '\0' && strlen(zone) < sizeof s_settings.tz) {
        snprintf(s_settings.tz, sizeof s_settings.tz, "%s", zone);
    } else {
        int32_t offset = offset_at(unix_now());
        int32_t east = offset < 0 ? -offset : offset;
        int32_t hours = east / 3600, minutes = east % 3600 / 60;
        char    sign = offset < 0 ? '-' : '+', posix_sign = offset < 0 ? '+' : '-';
        if (minutes == 0) {
            snprintf(s_settings.tz, sizeof s_settings.tz, "<%c%02d>%c%d", sign, (int)hours, posix_sign,
                     (int)hours);
        } else {
            snprintf(s_settings.tz, sizeof s_settings.tz, "<%c%02d%02d>%c%d:%02d", sign, (int)hours,
                     (int)minutes, posix_sign, (int)hours, (int)minutes);
        }
        setenv("TZ", s_settings.tz, 1);
        tzset();
    }
    char problem[APPCONF_PROBLEM_MAX];
    if (!appconf_validate(&s_settings, problem, sizeof problem)) {
        /* A language the device does not know: the store stays one the
         * device could have, and every setting can still be changed. */
        log_line('W', "sim", "%s: %s", s_options.language, problem);
        snprintf(s_settings.language, sizeof s_settings.language, "en");
    }
    words_use(s_settings.language);
    gfx_font_use(s_options.jersey ? GFX_FAMILY_JERSEY : GFX_FAMILY_DEPARTURE_MONO);
    load_glyphs();
    if (!load_mocks()) {
        return 1;
    }
    if (pipe(s_jobs_done) != 0) {
        return 1;
    }
    pthread_t thread;
    pthread_create(&thread, NULL, network_thread, NULL);

    gfx_init(&s_screen, s_bits, SCREEN_WIDTH, SCREEN_HEIGHT);
    s_menu = scene_menu(&s_menu_entry, 0);
    wm_init(&s_wm, s_menu, s_menu, draw_header, NULL);
    notifications_start(&NOTIFICATIONS);
    app_delivery_init(&s_delivery);
    if (!load_app()) {
        return 1;
    }

    int listening = socket(AF_INET, SOCK_STREAM, 0);
    int yes = 1;
    setsockopt(listening, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_port = htons((uint16_t)s_options.port) };
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(listening, (struct sockaddr *)&address, sizeof address) != 0 || listen(listening, 8) != 0) {
        log_line('E', "sim", "port %d: %s", s_options.port, strerror(errno));
        return 1;
    }
    /* Port 0 is whichever the system assigned: read from the socket that holds it, so no other
     * process can have taken it between the choice and the bind. */
    socklen_t address_size = sizeof address;
    if (getsockname(listening, (struct sockaddr *)&address, &address_size) == 0) {
        s_options.port = ntohs(address.sin_port);
    }
    if (s_options.port_file != NULL && !write_port_file()) {
        log_line('E', "sim", "%s: %s", s_options.port_file, strerror(errno));
        return 1;
    }
    log_line('I', "sim", "the device is at http://127.0.0.1:%d", s_options.port);

    while (!s_is_stopping) {
        /* System calls can be made inside an application handler. Deliver
         * the clock change after it returns, without reentering the module. */
        if (s_time_changed) {
            s_time_changed = false;
            intent(HOST_INTENT_TIME_CHANGED);
        }
        deadline_id_t due;
        while (deadline_table_take_due(&s_deadlines, monotonic_ms(), &due)) {
            answer_due(&due);
        }
        show();
        dispatch_job();
        int64_t nearest = deadline_table_nearest(&s_deadlines);
        int64_t wait_ms = nearest == DEADLINE_NONE ? WAIT_MAX_MS : nearest - monotonic_ms();
        if (wait_ms > WAIT_MAX_MS) {
            wait_ms = WAIT_MAX_MS;
        }
        if (wait_ms < 0) {
            wait_ms = 0;
        }
        fd_set ready;
        FD_ZERO(&ready);
        FD_SET(listening, &ready);
        FD_SET(s_jobs_done[0], &ready);
        struct timeval timeout = { .tv_sec = (time_t)(wait_ms / MS_PER_SECOND),
                                   .tv_usec = (int)(wait_ms % MS_PER_SECOND) * 1000 };
        int            highest = listening > s_jobs_done[0] ? listening : s_jobs_done[0];
        if (select(highest + 1, &ready, NULL, NULL, &timeout) <= 0) {
            continue;
        }
        if (FD_ISSET(s_jobs_done[0], &ready)) {
            job_t *job;
            if (read(s_jobs_done[0], &job, sizeof job) == (ssize_t)sizeof job) {
                s_job_active = false;
                if (accepts_job(job)) {
                    s_outcome.status = 0;
                    s_outcome.is_told = s_outcome.is_lost = false;
                    deliver_to_app(job);
                    int  status = s_outcome.status;
                    bool is_interrupted = !s_outcome.is_told && s_outcome.is_lost;
                    if (job->is_poll) {
                        finish_poll(job);
                    } else if (is_interrupted) {
                        /* As the device: the application always learns what became of its request. */
                        log_line('W', "sim", "%s/request %d: the answer was interrupted", s_options.app,
                                 job->number);
                        app_delivery_t failed = { .kind = APP_DELIVERY_PIECE,
                                                  .request = job->number,
                                                  .http_status = HOST_FAILED_NO_ANSWER,
                                                  .headers = job->is_exchange ? &job->response_headers : NULL,
                                                  .flags = HOST_DATA_FAILED };
                        deliver(&failed);
                    }
                    /* As the device: an exchange told to its end has status 0 and is an answer. */
                    settle_outcome(status, is_interrupted, job->is_exchange && s_outcome.is_told);
                }
                free_job(job);
            }
        }
        if (FD_ISSET(listening, &ready)) {
            serve(listening);
        }
    }
    log_line('I', "sim", "stopping: %s is unloaded", s_options.app);
    if (s_app_scene != NULL) {
        wm_close(&s_wm, s_app_scene);
        app_scene_destroy(s_app_scene);
    }
    stop_fetcher();
    return 0;
}
