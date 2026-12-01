/* SPDX-License-Identifier: MIT */
#include "tinytest.h"
#include "app_update.h"
#include "app_install.h"
#include "catalog_stream.h"
#include "deadlines.h"
#include "events.h"
#include "launcher.h"
#include "nvs_fake.h"
#include "settings.h"
#include "esp_app_desc.h"
#include "freertos/task.h"

#include <assert.h>
#include <errno.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdlib.h>
#include <time.h>

/* Only target/JSON allocations are intercepted, never the fixture or libc. */
static void *allocations[1024];
static int   allocation_count, allocation_attempt, allocation_fail_at;
static bool  allocation_failed;
static bool  checking_install_policy;
static int   allocation_action_at;
static void (*during_allocation)(void);

static bool fail_allocation(void)
{
    /* The installer fake's own policy validation is outside target allocation
     * fault injection, just like fixture construction and libc. */
    if (checking_install_policy) {
        return false;
    }
    allocation_attempt++;
    if (allocation_attempt == allocation_action_at && during_allocation != NULL) {
        void (*action)(void) = during_allocation;
        during_allocation = NULL;
        action();
    }
    if (allocation_attempt == allocation_fail_at) {
        allocation_failed = true;
        errno = ENOMEM;
        return true;
    }
    return false;
}

static void remember_allocation(void *pointer)
{
    assert(pointer != NULL && allocation_count < (int)(sizeof allocations / sizeof allocations[0]));
    allocations[allocation_count++] = pointer;
}

static int allocation_index(void *pointer)
{
    for (int i = 0; i < allocation_count; i++) {
        if (allocations[i] == pointer) {
            return i;
        }
    }
    return -1;
}

static void *update_malloc(size_t size)
{
    if (fail_allocation()) {
        return NULL;
    }
    void *pointer = malloc(size);
    if (pointer != NULL) {
        remember_allocation(pointer);
    }
    return pointer;
}

static void *update_calloc(size_t count, size_t size)
{
    if (size != 0 && count > SIZE_MAX / size) {
        errno = ENOMEM;
        return NULL;
    }
    void *pointer = update_malloc(count * size);
    if (pointer != NULL) {
        memset(pointer, 0, count * size);
    }
    return pointer;
}

static void update_free(void *pointer)
{
    if (pointer == NULL) {
        return;
    }
    int index = allocation_index(pointer);
    assert(index >= 0);
    allocations[index] = allocations[--allocation_count];
    free(pointer);
}

static void *update_realloc(void *pointer, size_t size)
{
    if (pointer == NULL) {
        return update_malloc(size);
    }
    int index = allocation_index(pointer);
    assert(index >= 0);
    if (size == 0) {
        update_free(pointer);
        return NULL;
    }
    if (fail_allocation()) {
        return NULL;
    }
    void *replacement = realloc(pointer, size);
    if (replacement != NULL) {
        allocations[index] = replacement;
    }
    return replacement;
}

/* Use the real JSON tree so allocation faults exercise its ownership rules too. */
#define malloc  update_malloc
#define calloc  update_calloc
#define realloc update_realloc
#define free    update_free
#include "../../components/appstore/json_tree.c"
#undef malloc
#undef calloc
#undef realloc
#undef free

/* The stream fake delegates parsing/limits to the real parser, with faults at each API. */
#define catalog_stream_init   parser_init
#define catalog_stream_feed   parser_feed
#define catalog_stream_finish parser_finish
#include "../../components/appstore/catalog_stream.c"
#undef catalog_stream_init
#undef catalog_stream_feed
#undef catalog_stream_finish

static time_t  clock_base;
static int64_t elapsed_ms;
static time_t  update_time(time_t *out)
{
    time_t now = clock_base + (time_t)(elapsed_ms / 1000);
    if (out != NULL) {
        *out = now;
    }
    return now;
}

#define malloc update_malloc
#define calloc update_calloc
#define free   update_free
#define time   update_time
#include "../../main/app_update.c"
#undef malloc
#undef calloc
#undef free
#undef time

enum { FIXTURE_FILES = CATALOG_APP_FILES_MAX + 1, RECORDS_MAX = 128, SCRIPT_MAX = 8 };
/* Allow the fixture to express a name one byte beyond app_store.h's limit. */
typedef struct {
    char     name[MANIFEST_FILE_NAME_MAX + 2];
    uint32_t size;
    uint8_t  sha256[32];
} fixture_file_t;

typedef struct {
    char           name[APP_NAME_MAX + 1];
    char           version[APP_VERSION_MAX + 1];
    char           firmware[APP_VERSION_MAX + 1];
    char           author[APP_AUTHOR_MAX + 1];
    uint32_t       abi;
    size_t         file_count;
    fixture_file_t files[FIXTURE_FILES];
} package_t;

typedef struct {
    char   url[CATALOG_SOURCE_URL_MAX + 1];
    char   body[CATALOG_STREAM_MAX_BYTES + 2];
    size_t length;
    int    statuses[SCRIPT_MAX];
    bool   retry_decisions[SCRIPT_MAX];
    int    status_count, fetches;
    size_t fetch_limit;
    size_t failure_prefix, delivered_before_failure;
} source_t;

typedef struct {
    char                  name[APP_NAME_MAX + 1], version[APP_VERSION_MAX + 1];
    char                  source[CATALOG_SOURCE_URL_MAX + 1];
    uint32_t              installed_id;
    int                   source_index, file_count;
    catalog_stream_file_t files[CATALOG_APP_FILES_MAX];
} install_record_t;

static source_t          sources[CATALOG_SOURCES_MAX];
static int               source_count;
static app_manifest_t    stored[LAUNCHER_INSTALLED_MAX];
static int               stored_count;
static appconf_t         configuration;
static settings_watch_fn watcher;
static esp_app_desc_t    description;
static install_record_t  records[RECORDS_MAX];
static int               record_count, invalid_installs, install_failures;
static int               installer_refusals, install_attempts;
static int               commit_refusals;
static bool              install_retryable;
static const char       *install_problems[SCRIPT_MAX];
static bool              install_retry_decisions[SCRIPT_MAX];
static int               install_script_count;
static int               classified_status[SCRIPT_MAX], classification_count;
static int               last_fetch_source, last_fetch_attempt, last_fetch_status;
static bool              fail_save_time;
static uint32_t          requested_save_time;
static int               save_time_calls, save_time_failures;
static const char       *install_problem;
static int               radio_holds;
static bool              fail_task, fail_deadline, fail_init, fail_feed, fail_finish;
static bool              init_failed, feed_failed, finish_failed;
static catalog_stream_t *active_stream;
static bool              fetch_active;
static int64_t           delays[SCRIPT_MAX];
static int               delay_count;
static void (*during_delay)(void);
static void (*during_install)(void);
static void (*during_fetch)(void);
static bool           deadline_present;
static int64_t        deadline_at;
static int            deadline_failures;
static events_call_fn pending_completion;
static void          *completion_argument;
static void (*during_pending_completion)(void);
static int completion_dispatches;

struct update_fake_task {
    TaskFunction_t run;
    void          *argument;
    UBaseType_t    priority;
    bool           pending, active, deleted;
};
static struct update_fake_task tasks[32];
static TaskHandle_t            current_task;
static int                     task_creations;
static bool                    worker_deleted;

static int pending_tasks(void)
{
    int count = 0;
    for (size_t i = 0; i < sizeof tasks / sizeof tasks[0]; i++) {
        count += tasks[i].pending;
    }
    return count;
}
static jmp_buf task_finished;

void settings_read(appconf_t *copy)
{
    assert(copy != NULL);
    *copy = configuration;
}

void settings_watch(settings_watch_fn changed)
{
    assert(changed != NULL && watcher == NULL);
    watcher = changed;
}

/* The settings fake keeps the documented last-attempt value in shared fake NVS. */
uint32_t settings_load_app_update_time(void)
{
    nvs_handle_t handle;
    uint32_t     value = 0;
    if (nvs_open("update", NVS_READONLY, &handle) == ESP_OK) {
        nvs_get_u32(handle, "attempt", &value);
        nvs_close(handle);
    }
    return value;
}

bool settings_save_app_update_time(uint32_t seconds)
{
    requested_save_time = seconds;
    save_time_calls++;
    if (fail_save_time) {
        save_time_failures++;
        return false;
    }
    nvs_handle_t handle;
    if (nvs_open("update", NVS_READWRITE, &handle) != ESP_OK) {
        save_time_failures++;
        return false;
    }
    esp_err_t result = nvs_set_u32(handle, "attempt", seconds);
    if (result == ESP_OK) {
        result = nvs_commit(handle);
    }
    nvs_close(handle);
    save_time_failures += result != ESP_OK;
    return result == ESP_OK;
}

void settings_load_sources(char *text, size_t capacity)
{
    assert(text != NULL && capacity >= CATALOG_SOURCES_TEXT_MAX);
    size_t length = 0;
    text[0] = '\0';
    for (int i = 0; i < source_count; i++) {
        int written = snprintf(text + length, capacity - length, "%s%s", i ? "\n" : "", sources[i].url);
        assert(written > 0 && (size_t)written < capacity - length);
        length += (size_t)written;
    }
}

const esp_app_desc_t *esp_app_get_description(void)
{
    return &description;
}

int launcher_read_installed(app_manifest_t *copy, int capacity)
{
    assert(copy != NULL && capacity >= LAUNCHER_INSTALLED_MAX && current_task != NULL);
    memcpy(copy, stored, (size_t)stored_count * sizeof *copy);
    return stored_count;
}

BaseType_t xTaskCreate(TaskFunction_t run, const char *name, uint32_t stack, void *argument,
                       UBaseType_t priority, TaskHandle_t *handle)
{
    if (run == NULL || name == NULL || stack == 0 || priority >= 25 || fail_task) {
        return pdFAIL;
    }
    for (size_t i = 0; i < sizeof tasks / sizeof tasks[0]; i++) {
        if (tasks[i].pending || tasks[i].active) {
            continue;
        }
        tasks[i] = (struct update_fake_task){
            .run = run, .argument = argument, .priority = priority, .pending = true
        };
        task_creations++;
        if (handle != NULL) {
            *handle = &tasks[i];
        }
        return pdPASS;
    }
    return pdFAIL;
}

void vTaskDelete(TaskHandle_t handle)
{
    if (handle == NULL) {
        handle = current_task;
    }
    bool valid = false;
    for (size_t i = 0; i < sizeof tasks / sizeof tasks[0]; i++) {
        valid |= handle == &tasks[i] && (tasks[i].pending || tasks[i].active);
    }
    assert(valid);
    handle->pending = handle->active = false;
    handle->deleted = true;
    if (handle == current_task) {
        current_task = NULL;
        worker_deleted = true;
        longjmp(task_finished, 1);
    }
}

void vTaskDelay(TickType_t ticks)
{
    assert(current_task != NULL);
    elapsed_ms += ticks;
    /* Radio acquisition waits are not retries and have no documented exact cadence. */
    if (ticks >= 1000 && delay_count < SCRIPT_MAX) {
        delays[delay_count++] = ticks;
    }
    if (during_delay != NULL) {
        void (*action)(void) = during_delay;
        during_delay = NULL;
        action();
    }
}

void power_hold_radio(void)
{
    radio_holds++;
}

void power_release_radio(void)
{
    assert(radio_holds > 0);
    radio_holds--;
}

static bool online;
bool        wifi_is_online(void)
{
    return online;
}

void events_call_blocking(events_call_fn run, void *argument)
{
    assert(current_task != NULL && run != NULL && pending_completion == NULL);
    pending_completion = run;
    completion_argument = argument;
    TaskHandle_t worker = current_task;
    /* events.h: the caller waits while queued events are dispatched by the
     * main loop. Keep the worker active while an earlier due event runs. */
    current_task = NULL;
    if (during_pending_completion != NULL) {
        void (*action)(void) = during_pending_completion;
        during_pending_completion = NULL;
        action();
    }
    pending_completion(completion_argument);
    pending_completion = NULL;
    completion_argument = NULL;
    completion_dispatches++;
    current_task = worker;
}

bool deadlines_set_in(deadline_kind_t kind, uint32_t owner, int number, int64_t in_ms)
{
    /* events.h: completion changes main-loop state on that loop, after handoff. */
    CHECK(current_task == NULL);
    if (kind < 0 || kind >= DEADLINE_KINDS || number < 0 || in_ms < 0) {
        return false;
    }
    if (fail_deadline) {
        deadline_failures++;
        return false;
    }
    assert(kind == DEADLINE_APP_UPDATE && owner == 0 && number == 0);
    deadline_present = true;
    deadline_at = elapsed_ms + in_ms;
    return true;
}

void deadlines_cancel(deadline_kind_t kind, uint32_t owner, int number)
{
    assert(kind == DEADLINE_APP_UPDATE && owner == 0 && number == 0);
    deadline_present = false;
}

bool catalog_stream_init(catalog_stream_t *stream, const char *const *wanted, size_t count,
                         catalog_stream_entry_t *entries)
{
    if (stream == NULL || fetch_active) {
        return false;
    }
    active_stream = NULL;
    if (fail_init) {
        init_failed = true;
        return false;
    }
    if (!parser_init(stream, wanted, count, entries)) {
        return false;
    }
    active_stream = stream;
    return true;
}

bool catalog_stream_feed(catalog_stream_t *stream, const char *bytes, size_t length)
{
    if (stream == NULL || stream != active_stream || !fetch_active || (bytes == NULL && length != 0)) {
        return false;
    }
    if (fail_feed) {
        feed_failed = true;
        return false;
    }
    return parser_feed(stream, bytes, length);
}

bool catalog_stream_finish(catalog_stream_t *stream)
{
    if (stream == NULL || stream != active_stream || fetch_active) {
        return false;
    }
    active_stream = NULL;
    if (fail_finish) {
        finish_failed = true;
        return false;
    }
    return parser_finish(stream);
}

bool app_install_network_is_retryable(int status)
{
    /* app_install.h exposes the classifier as a collaborator, not its policy.
     * Script its decision independently; this test verifies delegation/retries,
     * not an undocumented mapping from HTTP status codes to retryability. */
    assert(classification_count < SCRIPT_MAX);
    classified_status[classification_count++] = status;
    /* app_install.h classifier and poller.h status output: classify the actual
     * result of this attempt. Decisions are independently scripted, including
     * a permanent failure following a retryable one. */
    CHECK(status == last_fetch_status);
    return sources[last_fetch_source].retry_decisions[last_fetch_attempt];
}

bool poller_fetch(const char *url, size_t limit, poller_take_fn take, void *context, int *status)
{
    if (url == NULL || limit == 0 || take == NULL || context != active_stream || status == NULL ||
        fetch_active || !(current_task != NULL)) {
        if (status != NULL) {
            *status = 0;
        }
        return false;
    }
    int index;
    for (index = 0; index < source_count; index++) {
        char expected[CATALOG_URL_MAX + 1];
        bool valid = catalog_url(sources[index].url, NULL, CATALOG_INDEX_FILE, expected, sizeof expected);
        assert(valid);
        if (strcmp(url, expected) == 0) {
            break;
        }
    }
    if (index == source_count) {
        *status = 404;
        return false;
    }
    source_t *source = &sources[index];
    int       attempt = source->fetches++;
    assert(attempt < SCRIPT_MAX);
    last_fetch_source = index;
    last_fetch_attempt = attempt;
    source->fetch_limit = limit;
    *status = source->status_count
                  ? source->statuses[attempt < source->status_count ? attempt : source->status_count - 1]
                  : 200;
    last_fetch_status = *status;
    if (during_fetch != NULL) {
        void (*action)(void) = during_fetch;
        during_fetch = NULL;
        action();
    }
    if (*status != 200) {
        if (attempt == 0 && source->failure_prefix != 0) {
            assert(source->failure_prefix < source->length && source->failure_prefix <= limit);
            fetch_active = true;
            if (take(context, (const uint8_t *)source->body, source->failure_prefix)) {
                source->delivered_before_failure = source->failure_prefix;
            }
            fetch_active = false;
        }
        return false;
    }
    fetch_active = true;
    bool received = true;
    for (size_t offset = 0; offset < source->length;) {
        size_t length = source->length - offset;
        if (length > 997) {
            length = 997;
        }
        if (length > limit - offset || !take(context, (const uint8_t *)source->body + offset, length)) {
            *status = HOST_FAILED_NO_ANSWER;
            last_fetch_status = *status;
            received = false;
            break;
        }
        offset += length;
    }
    fetch_active = false;
    return received;
}

static int hex_digit(char value)
{
    if (value >= '0' && value <= '9') {
        return value - '0';
    }
    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }
    if (value >= 'A' && value <= 'F') {
        return value - 'A' + 10;
    }
    return -1;
}

static bool read_files(const json_t *files, install_record_t *record)
{
    if (!json_is_array(files) || json_count(files) < 2 || json_count(files) > CATALOG_APP_FILES_MAX) {
        return false;
    }
    record->file_count = json_count(files);
    uint64_t data_bytes = 0;
    for (int i = 0; i < record->file_count; i++) {
        const json_t *item = json_at(files, i);
        const json_t *name = json_get(item, "name"), *size = json_get(item, "size");
        const json_t *hash = json_get(item, "sha256");
        if (!json_is_string(name) || name->text[0] == '\0' || name->text[0] == '.' ||
            strlen(name->text) > MANIFEST_FILE_NAME_MAX || !json_is_number(size) || !size->is_whole ||
            size->number < 1 || size->number > UINT32_MAX || !json_is_string(hash) ||
            strlen(hash->text) != 64) {
            return false;
        }
        for (const char *at = name->text; *at != '\0'; at++) {
            if (!(*at >= 'a' && *at <= 'z') && !(*at >= '0' && *at <= '9') && *at != '.' && *at != '-' &&
                *at != '_') {
                return false;
            }
        }
        size_t length = strlen(name->text);
        if (length >= 4 && strcmp(name->text + length - 4, ".new") == 0) {
            return false;
        }
        catalog_stream_file_t *file = &record->files[i];
        strcpy(file->name, name->text);
        file->size = (uint32_t)size->number;
        if (i > 0 && i < record->file_count - 1) {
            data_bytes += ((uint64_t)file->size + MANIFEST_FILE_BLOCK_BYTES - 1) / MANIFEST_FILE_BLOCK_BYTES *
                          MANIFEST_FILE_BLOCK_BYTES;
        }
        for (int j = 0; j < 32; j++) {
            int high = hex_digit(hash->text[j * 2]), low = hex_digit(hash->text[j * 2 + 1]);
            if (high < 0 || low < 0) {
                return false;
            }
            file->sha256[j] = (uint8_t)(high * 16 + low);
        }
        for (int j = 0; j < i; j++) {
            if (strcmp(file->name, record->files[j].name) == 0) {
                return false;
            }
        }
    }
    return data_bytes <= MANIFEST_FILES_MAX_BYTES && strcmp(record->files[0].name, "app.wasm") == 0 &&
           strcmp(record->files[record->file_count - 1].name, "manifest.json") == 0 &&
           record->files[0].size <= MANIFEST_MODULE_MAX_BYTES &&
           /* Guide, "Builder limits": packaged manifest is at most 8192 bytes. */
           record->files[record->file_count - 1].size <= 8192;
}

const char *app_install_run(const char *source, int source_index, const char *name, const json_t *files,
                            const app_install_options_t *options)
{
    install_record_t record = { 0 };
    int              installed = 0;
    while (installed < stored_count && (name == NULL || strcmp(stored[installed].name, name) != 0)) {
        installed++;
    }
    if (!(current_task != NULL) || radio_holds == 0 || source == NULL || source_index < 0 ||
        source_index >= source_count || strcmp(source, sources[source_index].url) != 0 ||
        installed == stored_count || !app_manifest_is_valid_name(name) || options == NULL ||
        options->retryable == NULL || options->installed_id == 0 ||
        options->installed_id != stored[installed].id || options->version == NULL ||
        strlen(options->version) > APP_VERSION_MAX || options->confirm_system != NULL ||
        options->approved_authorities != 0) {
        invalid_installs++;
        return "Invalid value.";
    }
    install_attempts++;
    *options->retryable = false;
    /* app_install.c, install_file refuses zero/oversized files. Expected package
     * refusals are separate from invalid harness use so boundary cases can run. */
    if (!read_files(files, &record)) {
        installer_refusals++;
        return "Invalid catalog entry.";
    }
    record.installed_id = options->installed_id;
    record.source_index = source_index;
    strcpy(record.name, name);
    strcpy(record.source, source);
    strcpy(record.version, options->version);
    assert(record_count < RECORDS_MAX);
    records[record_count++] = record;
    if (during_install != NULL) {
        void (*action)(void) = during_install;
        during_install = NULL;
        action();
    }
    /* app_install.h selects an exact installed ID; commit_install in
     * app_install.c rechecks that selection and app_auto_update before writing. */
    if (stored[installed].id != options->installed_id || !configuration.app_auto_update) {
        commit_refusals++;
        return stored[installed].id != options->installed_id ? "App or source changed."
                                                             : "Automatic updates disabled.";
    }
    *options->retryable = false;
    if (install_attempts <= install_script_count) {
        *options->retryable = install_retry_decisions[install_attempts - 1];
        const char *problem = install_problems[install_attempts - 1];
        if (problem != NULL) {
            return problem;
        }
    }
    if (install_failures > 0) {
        install_failures--;
        *options->retryable = install_retryable;
        return install_problem;
    }
    /* app_install.c, commit_install: automatic commits must pass the real
     * app_update_policy.h policy, including a parseable firmware version.
     * These fixtures carry no privileges or destinations in either manifest. */
    char previous[256], candidate[256];
    snprintf(previous, sizeof previous, "{\"name\":\"%s\",\"title\":\"App\",\"abi\":3,\"version\":\"%s\"}",
             name, stored[installed].version);
    snprintf(candidate, sizeof candidate, "{\"name\":\"%s\",\"title\":\"App\",\"abi\":3,\"version\":\"%s\"}",
             name, options->version);
    checking_install_policy = true;
    bool allowed = app_update_policy_allows(previous, candidate, options->version, description.version);
    checking_install_policy = false;
    if (!allowed) {
        commit_refusals++;
        return "Update requires manual installation.";
    }
    strcpy(stored[installed].version, options->version);
    stored[installed].id += 100000;
    return NULL;
}

static void set_enabled(bool value)
{
    appconf_t before = configuration;
    configuration.app_auto_update = value;
    if (watcher != NULL) {
        watcher(&before, &configuration);
    }
}

static void reset_case(void)
{
    /* Plan "Before the commit": no case inherits resources, state or injected faults. */
    assert(allocation_count == 0 && radio_holds == 0 && !(pending_tasks() != 0) && !(current_task != NULL));
    nvs_fake_reset();
    memset(sources, 0, sizeof sources);
    memset(stored, 0, sizeof stored);
    memset(records, 0, sizeof records);
    memset(delays, 0, sizeof delays);
    source_count = 1;
    strcpy(sources[0].url, CATALOG_OFFICIAL_SOURCE);
    strcpy(sources[0].body, "{\"catalog\":1,\"apps\":[]}");
    sources[0].length = strlen(sources[0].body);
    stored_count = record_count = invalid_installs = install_failures = 0;
    install_retryable = false;
    memset(install_problems, 0, sizeof install_problems);
    memset(install_retry_decisions, 0, sizeof install_retry_decisions);
    install_script_count = 0;
    installer_refusals = install_attempts = commit_refusals = 0;
    classification_count = 0;
    last_fetch_source = last_fetch_attempt = last_fetch_status = 0;
    memset(classified_status, 0, sizeof classified_status);
    fail_save_time = false;
    requested_save_time = 0;
    save_time_calls = save_time_failures = 0;
    install_problem = "Download failed.";
    configuration = (appconf_t){ .app_auto_update = true };
    watcher = NULL;
    strcpy(description.version, "0.2.1");
    clock_base = 1800000000;
    elapsed_ms = 0;
    s_running = false;
    memset(tasks, 0, sizeof tasks);
    current_task = NULL;
    task_creations = 0;
    worker_deleted = false;
    fail_task = fail_deadline = fail_init = fail_feed = fail_finish = false;
    init_failed = feed_failed = finish_failed = false;
    active_stream = NULL;
    fetch_active = false;
    allocation_attempt = allocation_fail_at = 0;
    allocation_action_at = 0;
    during_allocation = NULL;
    allocation_failed = false;
    delay_count = deadline_failures = 0;
    during_delay = NULL;
    during_install = NULL;
    during_fetch = NULL;
    pending_completion = NULL;
    completion_argument = NULL;
    during_pending_completion = NULL;
    completion_dispatches = 0;
    deadline_present = false;
    deadline_at = 0;
    online = true;
}

static void finish_case(void)
{
    /* power.h matching holds; json_tree.h ownership; settings.h/NVS handles close on failure. */
    CHECK(radio_holds == 0);
    CHECK(allocation_count == 0);
    CHECK(nvs_fake_open_handles() == 0);
    CHECK(invalid_installs == 0);
    CHECK(!(pending_tasks() != 0) && !(current_task != NULL));
    /* events.h blocking calls return only after dispatch, leaving no queued call. */
    CHECK(pending_completion == NULL && during_pending_completion == NULL);
    /* A completed/abandoned stream must not retain dangling fixture pointers between cases. */
    active_stream = NULL;
    watcher = NULL;
    nvs_fake_reset();
}

static void run_worker(void)
{
    /* app_update.h: a due enabled check creates a worker. */
    CHECK(pending_tasks() == 1);
    if (pending_tasks() == 0) {
        return;
    }
    for (size_t i = 0; i < sizeof tasks / sizeof tasks[0]; i++) {
        if (tasks[i].pending) {
            current_task = &tasks[i];
            break;
        }
    }
    current_task->pending = false;
    current_task->active = true;
    /* specification.md, Priorities table: app_update belongs to background, priority 4. */
    CHECK(current_task->priority == 4);
    worker_deleted = false;
    if (setjmp(task_finished) == 0) {
        current_task->run(current_task->argument);
        /* FreeRTOS task functions must delete themselves, rather than return. */
        CHECK(worker_deleted);
    }
    /* app_update.h: completion permits the next due check. */
    CHECK(worker_deleted && pending_tasks() == 0);
}

static void run_due(void)
{
    app_update_is_due();
    run_worker();
}

static void installed_app(const char *name, const char *version, uint32_t id)
{
    assert(stored_count < LAUNCHER_INSTALLED_MAX);
    app_manifest_t *app = &stored[stored_count++];
    strcpy(app->name, name);
    strcpy(app->version, version);
    app->id = id;
    app->abi = 3;
}

static package_t package(const char *name, const char *version, size_t count)
{
    assert(count <= FIXTURE_FILES);
    package_t value = { .abi = 3, .file_count = count };
    strcpy(value.name, name);
    strcpy(value.version, version);
    strcpy(value.author, "Ada");
    for (size_t i = 0; i < count; i++) {
        fixture_file_t *file = &value.files[i];
        snprintf(file->name, sizeof file->name, "data%zu.txt", i);
        if (i == 0) {
            strcpy(file->name, "app.wasm");
        } else if (i == count - 1) {
            strcpy(file->name, "manifest.json");
        }
        file->size = (uint32_t)(123 + i * 17);
        for (size_t j = 0; j < sizeof file->sha256; j++) {
            file->sha256[j] = (uint8_t)(0x12 + j * 7 + i);
        }
    }
    return value;
}

static void append_text(source_t *source, const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    int written = vsnprintf(source->body + source->length, sizeof source->body - source->length, format,
                            arguments);
    va_end(arguments);
    assert(written >= 0 && (size_t)written < sizeof source->body - source->length);
    source->length += (size_t)written;
}

static void catalog(int index, const package_t *packages, int count)
{
    source_t *source = &sources[index];
    source->length = 0;
    append_text(source, "{\"catalog\":1,\"apps\":[");
    for (int i = 0; i < count; i++) {
        const package_t *entry = &packages[i];
        append_text(source, "%s{\"name\":\"%s\",\"version\":\"%s\",\"abi\":%u,", i ? "," : "", entry->name,
                    entry->version, entry->abi);
        if (entry->firmware[0] != '\0') {
            append_text(source, "\"firmware\":\"%s\",", entry->firmware);
        }
        if (entry->author[0] != '\0') {
            append_text(source, "\"author\":\"%s\",", entry->author);
        }
        append_text(source, "\"files\":[");
        for (size_t j = 0; j < entry->file_count; j++) {
            const fixture_file_t *file = &entry->files[j];
            append_text(source, "%s{\"name\":\"%s\",\"size\":%u,\"sha256\":\"", j ? "," : "", file->name,
                        file->size);
            for (size_t byte = 0; byte < sizeof file->sha256; byte++) {
                append_text(source, "%02x", file->sha256[byte]);
            }
            append_text(source, "\"}");
        }
        append_text(source, "]}");
    }
    append_text(source, "]}");
}

static package_t setup_update(void)
{
    installed_app("clock", "0.1.0", 714);
    package_t entry = package("clock", "0.3.0", 2);
    catalog(0, &entry, 1);
    return entry;
}

static void check_record(int index, int source, const package_t *entry, uint32_t installed_id)
{
    /* app_install.h exact selected ID; specification "Catalogs": source, version, file sizes/hashes. */
    CHECK(index < record_count);
    if (index >= record_count) {
        return;
    }
    const install_record_t *record = &records[index];
    CHECK(record->installed_id == installed_id);
    CHECK(record->source_index == source);
    CHECK_STR(record->source, sources[source].url);
    CHECK_STR(record->name, entry->name);
    CHECK_STR(record->version, entry->version);
    CHECK(record->file_count == (int)entry->file_count);
    for (int i = 0; i < record->file_count && (size_t)i < entry->file_count; i++) {
        CHECK_STR(record->files[i].name, entry->files[i].name);
        CHECK(record->files[i].size == entry->files[i].size);
        CHECK(memcmp(record->files[i].sha256, entry->files[i].sha256, 32) == 0);
    }
}

static void check_unchanged(void)
{
    /* app_update_policy.h: only strictly newer stable releases may replace the installed package. */
    CHECK_STR(stored[0].version, "0.1.0");
    CHECK(stored[0].id == 714);
    CHECK(record_count == 0);
}

static void test_schedule(void)
{
    static const struct {
        time_t   now;
        uint32_t last;
        int64_t  wait;
    } cases[] = {
        { 1800000000, 0, 30000 },
        { 0, 0, 30000 },
        { 0, 1, 86400000 },
        { -1, 1, 86400000 },
        { (time_t)UINT32_MAX + 1, 1, 86400000 },
        { 1800000000, 1800000001, 86400000 },
        { 1800000000, 1799996400, 82800000 },
        { 1800000000, 1799913600, 30000 },
        { 1800000000, 1799913601, 30000 },
        { 1800000000, 1799913631, 31000 },
        { 1800000000, 1, 86400000 },
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        reset_case();
        clock_base = cases[i].now;
        settings_save_app_update_time(cases[i].last);
        app_update_start();
        /* app_update_schedule.h: first enable soon, daily thereafter, unknown/rollback waits a day. */
        CHECK(deadline_present && deadline_at == cases[i].wait);
        finish_case();
    }

    reset_case();
    setup_update();
    set_enabled(false);
    app_update_start();
    app_update_is_due();
    /* OpenAPI Settings.app_auto_update: disabled means no automatic work. */
    CHECK(!(pending_tasks() != 0) && !deadline_present && settings_load_app_update_time() == 0);
    CHECK(record_count == 0 && sources[0].fetches == 0);
    set_enabled(true);
    /* app_update_schedule.h: enabling checks soon; disabling cancels the pending daily check. */
    CHECK(deadline_present && deadline_at == 30000);
    set_enabled(true);
    /* settings.h watchers may see unrelated changes; app_update_schedule.h keeps the pending first check. */
    CHECK(deadline_present && deadline_at == 30000);
    set_enabled(false);
    CHECK(!deadline_present);
    set_enabled(true);
    elapsed_ms = deadline_at;
    deadline_present = false;
    app_update_is_due();
    app_update_is_due();
    set_enabled(false);
    set_enabled(true);
    /* app_update.h: a due enabled check has one worker, including re-enabling while it runs. */
    CHECK(pending_tasks() == 1 && task_creations == 1 && !deadline_present);
    run_worker();
    /* settings.h last attempt UTC seconds; OpenAPI daily checking; power.h matching release. */
    CHECK(settings_load_app_update_time() == 1800000030);
    CHECK(deadline_present && deadline_at - elapsed_ms == 86400000);
    CHECK_STR(stored[0].version, "0.3.0");
    elapsed_ms = deadline_at;
    deadline_present = false;
    run_due();
    /* app_update_policy.h: an already installed version is not installed again the next day. */
    CHECK(record_count == 1 && settings_load_app_update_time() == 1800086430);
    finish_case();
}

static void test_selection(void)
{
    static const struct {
        const char *installed, *candidate, *firmware, *current;
        uint32_t    abi;
        bool        allowed;
    } cases[] = {
        { "0.1.0", "0.3.0", "", "0.2.1", 3, true },           { "0.1.9", "0.1.10", "", "0.2.1", 3, true },
        { "0.9.9", "0.10.0", "", "0.2.1", 3, true },          { "0.1.0", "0.1.0", "", "0.2.1", 3, false },
        { "0.1.0", "0.0.9", "", "0.2.1", 3, false },          { "", "0.3.0", "", "0.2.1", 3, false },
        { "0.1.0", "0.3.0-rc1", "", "0.2.1", 3, false },      { "0.1.0", "00.3.0", "", "0.2.1", 3, false },
        { "broken", "0.3.0", "", "0.2.1", 3, false },         { "0.1.0", "broken", "", "0.2.1", 3, false },
        { "0.1.0", "0.3.0", "0.2.0", "0.2.1", 3, true },      { "0.1.0", "0.3.0", "0.2.1", "0.2.1", 3, true },
        { "0.1.0", "0.3.0", "0.2.2", "0.2.1", 3, false },     { "0.1.0", "0.3.0", "bad", "0.2.1", 3, false },
        { "0.1.0", "0.3.0", "0.2.0", "bad", 3, false },       { "0.1.0", "0.3.0", "", "0.2.1", 2, false },
        { "0.1.0", "0.3.0", "", "0.2.1", 4, false },          { "0.1.0", "0.3.0", "", "0.2.1", 259, false },
        { "0.1.0", "0.3.0", "", "0.2.1", UINT32_MAX, false },
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        reset_case();
        package_t entry = setup_update();
        strcpy(stored[0].version, cases[i].installed);
        strcpy(entry.version, cases[i].candidate);
        strcpy(entry.firmware, cases[i].firmware);
        strcpy(description.version, cases[i].current);
        entry.abi = cases[i].abi;
        catalog(0, &entry, 1);
        run_due();
        /* app_update_policy.h stable/increasing; app_abi.h's explicit supported
         * set excludes 259 and UINT32_MAX without truncation; specification,
         * Application: minimum firmware. Refusal preserves both ID and version. */
        CHECK_STR(stored[0].version, cases[i].allowed ? cases[i].candidate : cases[i].installed);
        CHECK(stored[0].id == (cases[i].allowed ? 100714u : 714u));
        CHECK(record_count == (cases[i].allowed ? 1 : 0));
        if (cases[i].allowed) {
            check_record(0, 0, &entry, 714);
        }
        finish_case();
    }
    reset_case();
    setup_update();
    package_t uninstalled = package("weather", "0.3.0", 2);
    catalog(0, &uninstalled, 1);
    run_due();
    /* OpenAPI app_auto_update checks installed applications, never adds catalog-only applications. */
    check_unchanged();
    CHECK(stored_count == 1);
    finish_case();
}

static void test_installer_policy_refusal(void)
{
    reset_case();
    package_t entry = setup_update();
    strcpy(description.version, "bad");
    run_due();
    /* app_update_policy.h: both manifests must parse on this host. The real
     * installer checks firmware even when the catalog has no minimum; refusal
     * leaves the installed package intact and is not a retryable failure. */
    CHECK_STR(stored[0].version, "0.1.0");
    CHECK(stored[0].id == 714);
    CHECK(install_attempts == 1 && commit_refusals == 1 && record_count == 1);
    CHECK(delay_count == 0);
    check_record(0, 0, &entry, 714);
    finish_case();
}

static void test_installed_ids(void)
{
    /* app_install.h: automatic selection carries the exact uint32_t package ID.
     * specification.md, Ownership and invariants: nonzero 31-bit package IDs. */
    const uint32_t ids[] = { 65535, 65536, 0x12345678 };
    for (size_t i = 0; i < sizeof ids / sizeof ids[0]; i++) {
        reset_case();
        package_t entry = setup_update();
        stored[0].id = ids[i];
        run_due();
        CHECK(record_count == 1);
        check_record(0, 0, &entry, ids[i]);
        CHECK_STR(stored[0].version, "0.3.0");
        finish_case();
    }
}

static void test_file_name_limits(void)
{
    for (int excess = 0; excess < 2; excess++) {
        reset_case();
        setup_update();
        package_t entry = package("clock", "0.3.0", 3);
        strcpy(entry.files[1].name, excess ? "abcdefghijklmnopqrst.txt" : "abcdefghijklmnopqrs.txt");
        catalog(0, &entry, 1);
        run_due();
        /* app_store.h, data filenames: 1-23 characters. The longest name
         * reaches app_install.h unchanged; a 24-character name cannot install. */
        CHECK_STR(stored[0].version, excess ? "0.1.0" : "0.3.0");
        CHECK(stored[0].id == (excess ? 714u : 100714u));
        CHECK(record_count == (excess ? 0 : 1));
        if (!excess) {
            check_record(0, 0, &entry, 714);
        }
        finish_case();
    }
}

static void test_sources_and_authors(void)
{
    for (int origin = 0; origin < CATALOG_SOURCES_MAX; origin++) {
        for (int reserved = 0; reserved < 3; reserved++) {
            reset_case();
            source_count = CATALOG_SOURCES_MAX;
            for (int i = 1; i < source_count; i++) {
                snprintf(sources[i].url, sizeof sources[i].url, "https://source%d.invalid/catalog", i);
                catalog(i, NULL, 0);
            }
            package_t entry = setup_update();
            strcpy(entry.author, reserved == 1 ? "pErInKpHeRaL" : reserved == 2 ? "" : "Ada");
            catalog(0, NULL, 0);
            catalog(origin, &entry, 1);
            run_due();
            bool allowed = reserved != 1 || origin == 0;
            /* catalog.h: reserved project author only at official source; legacy author may be absent. */
            CHECK_STR(stored[0].version, allowed ? "0.3.0" : "0.1.0");
            CHECK(record_count == (allowed ? 1 : 0));
            if (allowed) {
                check_record(0, origin, &entry, 714);
            }
            finish_case();
        }
    }
}

static void test_overlapping_sources(void)
{
    /* Documentation gap: specification.md, Catalogs and catalog.h fix the
     * official source first, but do not specify ownership of duplicate names
     * after an invalid entry or an unavailable earlier index. Do not assert
     * which source wins, whether the later source is fetched, or an install
     * count. Verify only app_install.h's selected identity and exact metadata
     * for any attempt, plus documented cleanup. This is not a firmware finding. */
    for (int unavailable = 0; unavailable < 2; unavailable++) {
        reset_case();
        package_t earlier = setup_update();
        source_count = 2;
        strcpy(sources[1].url, "https://later.invalid/catalog");
        package_t later = earlier;
        strcpy(later.version, "0.4.0");
        later.files[0].sha256[0] ^= 0x55;
        catalog(1, &later, 1);
        if (unavailable) {
            sources[0].status_count = 1;
            sources[0].statuses[0] = 403;
            sources[0].retry_decisions[0] = false;
        } else {
            strcpy(earlier.version, "invalid");
            catalog(0, &earlier, 1);
        }
        run_due();
        for (int i = 0; i < record_count; i++) {
            /* app_update_policy.h rejects the earlier invalid version; any
             * accepted attempt must carry the later valid entry's identity. */
            check_record(i, 1, &later, 714);
        }
        finish_case();
    }
}

static void test_mixed_applications(void)
{
    reset_case();
    const char *names[] = { "clock", "weather", "timer", "air" };
    const char *versions[] = { "0.1.0", "0.5.0", "0.2.0", "0.9.0" };
    const char *candidates[] = { "0.4.0", "0.3.0", "0.7.0", "0.8.0" };
    package_t   entries[4];
    for (int i = 0; i < 4; i++) {
        installed_app(names[i], versions[i], (uint32_t)(710 + i));
        entries[i] = package(names[i], candidates[i], 3);
        snprintf(entries[i].files[1].name, sizeof entries[i].files[1].name, "%s.txt", names[i]);
        for (size_t j = 0; j < entries[i].file_count; j++) {
            entries[i].files[j].size += (uint32_t)(i * 131);
            for (size_t k = 0; k < sizeof entries[i].files[j].sha256; k++) {
                entries[i].files[j].sha256[k] ^= (uint8_t)(i * 23);
            }
        }
    }
    package_t shuffled[] = { entries[2], entries[0], entries[3], entries[1] };
    catalog(0, shuffled, 4);
    run_due();
    /* app_update_policy.h: each installed version determines its own eligibility;
     * catalog_stream.h indexes by wanted name, regardless of catalog ordering.
     * app_install.h selects that exact ID; Catalogs specifies exact file metadata. */
    CHECK(record_count == 2);
    for (int i = 0; i < 4; i++) {
        bool newer = i == 0 || i == 2;
        CHECK_STR(stored[i].version, newer ? candidates[i] : versions[i]);
        CHECK(stored[i].id == (uint32_t)(710 + i + (newer ? 100000 : 0)));
        int count = 0;
        for (int j = 0; j < record_count; j++) {
            if (strcmp(records[j].name, names[i]) == 0) {
                count++;
                check_record(j, 0, &entries[i], (uint32_t)(710 + i));
            }
        }
        CHECK(count == (newer ? 1 : 0));
    }
    finish_case();
}

static void test_capacity(void)
{
    for (size_t files = 1; files <= FIXTURE_FILES; files++) {
        reset_case();
        setup_update();
        package_t entry = package("clock", "0.3.0", files);
        catalog(0, &entry, 1);
        run_due();
        bool valid = files >= 2 && files <= 8;
        /* specification "Catalogs": 2-8 unique files, module first, manifest last. */
        CHECK_STR(stored[0].version, valid ? "0.3.0" : "0.1.0");
        CHECK(record_count == (valid ? 1 : 0));
        if (valid) {
            check_record(0, 0, &entry, 714);
        }
        finish_case();
    }
    for (int invalid = 0; invalid < 3; invalid++) {
        reset_case();
        package_t entry = setup_update();
        if (invalid == 0) {
            entry = package("clock", "0.3.0", 3);
            strcpy(entry.files[1].name, "app.wasm");
        } else {
            strcpy(entry.files[invalid == 1 ? 0 : 1].name, "wrong.txt");
        }
        catalog(0, &entry, 1);
        run_due();
        /* specification "Catalogs": duplicate, missing module and missing manifest are refused. */
        check_unchanged();
        finish_case();
    }
    for (int installed = 0; installed <= LAUNCHER_INSTALLED_MAX; installed += LAUNCHER_INSTALLED_MAX) {
        reset_case();
        package_t entries[LAUNCHER_INSTALLED_MAX + 1];
        for (int i = 0; i <= installed; i++) {
            char name[APP_NAME_MAX + 1];
            snprintf(name, sizeof name, "app%d", i);
            if (i < installed) {
                installed_app(name, "0.1.0", (uint32_t)(800 + i));
            }
            entries[i] = package(name, "0.3.0", 8);
        }
        catalog(0, entries, installed + 1);
        run_due();
        /* specification "Catalogs": up to 24 installed; an index may list any number (guide limits). */
        CHECK(stored_count == installed && record_count == installed);
        for (int i = 0; i < installed; i++) {
            CHECK_STR(stored[i].version, "0.3.0");
            int record = 0;
            while (record < record_count && strcmp(records[record].name, entries[i].name) != 0) {
                record++;
            }
            check_record(record, 0, &entries[i], (uint32_t)(800 + i));
        }
        finish_case();
    }
    for (int past_limit = 0; past_limit < 2; past_limit++) {
        reset_case();
        package_t entry = setup_update();
        size_t    length = 512 * 1024 + (size_t)past_limit;
        memset(sources[0].body + sources[0].length, ' ', length - sources[0].length);
        sources[0].length = length;
        run_due();
        /* specification "Catalogs": index at most 512 KB; poller.h refuses bodies above max_bytes. */
        CHECK(sources[0].fetch_limit == 512 * 1024);
        CHECK_STR(stored[0].version, past_limit ? "0.1.0" : "0.3.0");
        if (!past_limit) {
            check_record(0, 0, &entry, 714);
        }
        finish_case();
    }
}

static void test_file_size_limits(void)
{
    /* specification.md, Application / Perinkpheral OS API: module <= 48 KB,
     * packaged data <= 64 KB in 4 KB blocks. Guide, Packaged manifest: <= 8192
     * bytes. Check exact forwarded metadata at each limit and refusal above it. */
    const uint32_t limits[] = { 48 * 1024, 64 * 1024, 8192 };
    for (int file = 0; file < 3; file++) {
        for (int excess = 0; excess < 2; excess++) {
            reset_case();
            setup_update();
            package_t entry = package("clock", "0.3.0", 3);
            entry.files[file].size = limits[file] + (uint32_t)excess;
            catalog(0, &entry, 1);
            run_due();
            CHECK_STR(stored[0].version, excess ? "0.1.0" : "0.3.0");
            CHECK(stored[0].id == (excess ? 714u : 100714u));
            CHECK(record_count == (excess ? 0 : 1));
            if (!excess) {
                check_record(0, 0, &entry, 714);
            }
            finish_case();
        }
    }
    reset_case();
    setup_update();
    package_t entry = package("clock", "0.3.0", 3);
    for (int i = 0; i < 3; i++) {
        entry.files[i].size = limits[i];
    }
    catalog(0, &entry, 1);
    run_due();
    /* The 65,536-byte data file must retain its full size through JSON conversion;
     * the module and manifest are excluded from the documented data quota. */
    CHECK_STR(stored[0].version, "0.3.0");
    CHECK(installer_refusals == 0);
    check_record(0, 0, &entry, 714);
    finish_case();

    for (int file = 0; file < 3; file++) {
        reset_case();
        setup_update();
        entry = package("clock", "0.3.0", 3);
        entry.files[file].size = 0;
        catalog(0, &entry, 1);
        run_due();
        /* catalog_stream.h successful parsing does not make an invalid package
         * installable. Guide, Files: every packaged data file is nonempty. */
        check_unchanged();
        finish_case();
    }
}

static void check_retry_delays(int retries)
{
    /* specification "Memory budget": at most three retries, after 2, 4 and 8 seconds. */
    CHECK(delay_count == retries);
    for (int i = 0; i < delay_count && i < retries; i++) {
        CHECK(delays[i] == (2000LL << i));
    }
}

static void test_retries(void)
{
    static const struct {
        const char *problem;
        bool        network;
        bool        retryable;
    } failures[] = {
        { "Not enough memory.", false, true }, { "Device busy.", false, true },
        { "Download failed.", true, true },    { "Download failed.", false, false },
        { "Invalid value.", false, false },
    };
    for (size_t kind = 0; kind < sizeof failures / sizeof failures[0]; kind++) {
        for (int recover = 0; recover < 2; recover++) {
            reset_case();
            package_t entry = setup_update();
            install_problem = failures[kind].problem;
            install_retryable = failures[kind].network;
            install_failures = recover ? 3 : 5;
            run_due();
            int  attempts = failures[kind].retryable ? 4 : 1;
            bool success = recover && failures[kind].retryable;
            /* specification "Memory budget": memory/busy/network retries are
             * bounded; app_install.h's retryable output scripts network refusal. */
            CHECK(record_count == attempts);
            CHECK_STR(stored[0].version, success ? "0.3.0" : "0.1.0");
            CHECK(stored[0].id == (success ? 100714u : 714u));
            for (int i = 0; i < record_count; i++) {
                check_record(i, 0, &entry, 714);
            }
            check_retry_delays(failures[kind].retryable ? 3 : 0);
            finish_case();
        }
    }
    reset_case();
    package_t entry = setup_update();
    install_script_count = 3;
    install_problems[0] = "Download failed.";
    install_retry_decisions[0] = true;
    install_problems[1] = "Invalid value.";
    install_retry_decisions[1] = false;
    /* The third result is success, exposing any replay of the permanent refusal. */
    run_due();
    /* specification.md, Memory budget: a permanent refusal must not be replayed,
     * even after a retryable download error; failure leaves the installed package. */
    CHECK(install_attempts == 2 && record_count == 2);
    CHECK_STR(stored[0].version, "0.1.0");
    CHECK(stored[0].id == 714);
    for (int i = 0; i < record_count; i++) {
        check_record(i, 0, &entry, 714);
    }
    check_retry_delays(1);
    finish_case();
    for (int retryable = 0; retryable < 2; retryable++) {
        for (int recover = 0; recover < 2; recover++) {
            reset_case();
            setup_update();
            for (int i = 0; i < 4; i++) {
                const int statuses[] = { 503, HOST_FAILED_TIMEOUT, 429, HOST_FAILED_NO_MEMORY };
                sources[0].statuses[i] = i == 3 && recover ? 200 : statuses[i];
                sources[0].retry_decisions[i] = retryable != 0;
            }
            sources[0].status_count = 4;
            run_due();
            /* app_install.h classifier supplies a scripted decision, not a
             * copied status policy. The updater forwards status unchanged and
             * follows that decision with the specification's bounded retries. */
            CHECK(sources[0].fetches == (retryable ? 4 : 1));
            CHECK_STR(stored[0].version, retryable && recover ? "0.3.0" : "0.1.0");
            check_retry_delays(retryable ? 3 : 0);
            finish_case();
        }
    }
    for (int same_status = 0; same_status < 2; same_status++) {
        reset_case();
        setup_update();
        sources[0].status_count = 3;
        sources[0].statuses[0] = 503;
        sources[0].statuses[1] = same_status ? 503 : 403;
        sources[0].statuses[2] = 200;
        sources[0].retry_decisions[0] = true;
        sources[0].retry_decisions[1] = false;
        run_due();
        /* app_install.h classifier: a permanent decision ends retries even
         * after a retryable failure, independent of whether the status changes. */
        CHECK(sources[0].fetches == 2);
        check_unchanged();
        check_retry_delays(1);
        finish_case();
    }
}

static void while_completion_is_pending(void)
{
    assert(current_task == NULL && pending_completion != NULL);
    app_update_is_due();
    /* events.h serial main-loop ownership; app_update.h one due worker: a due
     * event ahead of completion cannot start an overlapping catalog pass. */
    CHECK(task_creations == 1 && pending_tasks() == 0);
    CHECK(!deadline_present);
}

static void test_partial_catalog_retry(void)
{
    reset_case();
    package_t entry = setup_update();
    sources[0].statuses[0] = HOST_FAILED_TIMEOUT;
    sources[0].statuses[1] = 200;
    sources[0].status_count = 2;
    sources[0].retry_decisions[0] = true;
    sources[0].failure_prefix = sources[0].length - 2;
    run_due();
    /* poller.h can fail after delivering pieces; catalog_stream.h requires a
     * complete index. specification.md, Memory budget: retryable network failure
     * retries from a fresh response, installing the selected package only once. */
    CHECK(sources[0].delivered_before_failure == sources[0].failure_prefix);
    CHECK(sources[0].fetches == 2);
    CHECK(record_count == 1);
    CHECK_STR(stored[0].version, "0.3.0");
    CHECK(stored[0].id == 100714);
    check_record(0, 0, &entry, 714);
    check_retry_delays(1);
    finish_case();
}

static void test_completion_handoff(void)
{
    reset_case();
    setup_update();
    app_update_start();
    elapsed_ms = deadline_at;
    deadline_present = false;
    during_pending_completion = while_completion_is_pending;
    run_due();
    /* events.h: completion runs through the main loop, and the waiting worker
     * returns only afterwards. OpenAPI app_auto_update: the next pass is daily. */
    CHECK(completion_dispatches == 1 && during_pending_completion == NULL);
    CHECK(deadline_present && deadline_at - elapsed_ms == 86400000);
    CHECK(task_creations == 1);
    elapsed_ms = deadline_at;
    deadline_present = false;
    run_due();
    CHECK(task_creations == 2 && completion_dispatches == 2);
    CHECK(record_count == 1);
    finish_case();
}

static void test_unsigned_timestamps(void)
{
    const uint32_t clocks[] = { (uint32_t)INT32_MAX + 1u, UINT32_MAX };
    for (size_t i = 0; i < sizeof clocks / sizeof clocks[0]; i++) {
        reset_case();
        setup_update();
        clock_base = (time_t)clocks[i];
        run_due();
        /* settings.h stores last-attempt UTC seconds in uint32_t, including
         * the upper half. app_update_schedule.h resumes a day after that attempt. */
        CHECK(requested_save_time == clocks[i]);
        CHECK(settings_load_app_update_time() == clocks[i]);
        CHECK_STR(stored[0].version, "0.3.0");
        deadline_present = false;
        s_running = false;
        app_update_start();
        CHECK(deadline_present && deadline_at - elapsed_ms == 86400000);
        finish_case();
    }
}

static void disable_updates(void)
{
    set_enabled(false);
}

static void become_online(void)
{
    online = true;
}

static void replace_selected_package(void)
{
    strcpy(stored[0].version, "0.4.0");
    stored[0].id = 900;
}

static void test_install_commit_refusal(void)
{
    for (int changed_package = 0; changed_package < 2; changed_package++) {
        reset_case();
        setup_update();
        app_update_start();
        during_install = changed_package ? replace_selected_package : disable_updates;
        run_due();
        /* app_install.h, installed_id: update only the selected package.
         * OpenAPI app_auto_update: a disabled updater cannot commit.
         * app_install.c, commit_install enforces both again after downloading. */
        CHECK(commit_refusals == 1 && during_install == NULL);
        CHECK_STR(stored[0].version, changed_package ? "0.4.0" : "0.1.0");
        CHECK(stored[0].id == (changed_package ? 900u : 714u));
        CHECK(deadline_present == (changed_package != 0));
        check_retry_delays(0);
        finish_case();
    }
}

static void reenable_while_running(void)
{
    set_enabled(false);
    set_enabled(true);
    app_update_is_due();
    /* app_update.h: the active due pass remains the only worker when the setting is re-enabled. */
    CHECK(current_task != NULL && pending_tasks() == 0 && task_creations == 1);
    CHECK(!deadline_present);
}

static void test_wait_and_disable(void)
{
    for (int phase = 0; phase < 4; phase++) {
        reset_case();
        setup_update();
        app_update_start();
        online = phase >= 2;
        if (phase == 0) {
            during_delay = become_online;
        } else if (phase == 1 || phase == 3) {
            during_delay = disable_updates;
        }
        if (phase == 3) {
            install_problem = "Device busy.";
            install_failures = 5;
        }
        run_due();
        /* OpenAPI app_auto_update: disabling during a wait stops work; online worker can update. */
        CHECK_STR(stored[0].version, phase == 0 || phase == 2 ? "0.3.0" : "0.1.0");
        CHECK(record_count == (phase == 1 ? 0 : 1));
        CHECK(deadline_present == (phase == 0 || phase == 2));
        if (phase == 1) {
            CHECK(settings_load_app_update_time() == 0);
        }
        finish_case();
    }
    reset_case();
    setup_update();
    online = false;
    run_due();
    /* OpenAPI daily checking; settings.h records the last attempt even without a fetched catalog. */
    CHECK(record_count == 0 && sources[0].fetches == 0);
    CHECK(settings_load_app_update_time() == (uint32_t)update_time(NULL));
    CHECK(deadline_present && deadline_at - elapsed_ms == 86400000);
    finish_case();

    reset_case();
    setup_update();
    app_update_start();
    app_update_is_due();
    set_enabled(false);
    run_worker();
    /* OpenAPI disabled: a queued worker does no catalog/installation work. */
    check_unchanged();
    CHECK(settings_load_app_update_time() == 0 && !deadline_present);
    finish_case();

    static const time_t unknown_clocks[] = { 0, -1, (time_t)UINT32_MAX + 1 };
    for (size_t i = 0; i < sizeof unknown_clocks / sizeof unknown_clocks[0]; i++) {
        reset_case();
        setup_update();
        clock_base = unknown_clocks[i];
        run_due();
        app_update_start();
        /* settings.h zero is before the first attempt; app_update_schedule.h unknown attempts wait a day. */
        CHECK(settings_load_app_update_time() != 0);
        CHECK(deadline_present && deadline_at - elapsed_ms == 86400000);
        CHECK_STR(stored[0].version, "0.3.0");
        finish_case();
    }

    reset_case();
    setup_update();
    run_due();
    int preparation_allocations = allocation_attempt;
    finish_case();
    for (int index = 1; index <= preparation_allocations; index++) {
        reset_case();
        setup_update();
        app_update_start();
        allocation_action_at = index;
        during_allocation = disable_updates;
        run_due();
        /* OpenAPI app_auto_update: disabling during preparation prevents installation and cancels scheduling. */
        check_unchanged();
        CHECK(!deadline_present && during_allocation == NULL);
        finish_case();
    }
    reset_case();
    setup_update();
    app_update_start();
    install_failures = 5;
    install_problem = "Device busy.";
    during_install = disable_updates;
    run_due();
    /* OpenAPI app_auto_update: disabling before a retry leaves the selected installed package. */
    CHECK_STR(stored[0].version, "0.1.0");
    CHECK(stored[0].id == 714 && record_count == 1 && !deadline_present);
    check_retry_delays(0);
    finish_case();

    reset_case();
    setup_update();
    app_update_start();
    sources[0].statuses[0] = HOST_FAILED_TIMEOUT;
    sources[0].statuses[1] = 200;
    sources[0].status_count = 2;
    sources[0].retry_decisions[0] = true;
    during_fetch = disable_updates;
    run_due();
    /* OpenAPI app_auto_update: disabling during a fetch stops further work.
     * poller.h permits a retryable failed fetch; unlike the install commit fake,
     * this result remains retryable after the setting changes, before any delay. */
    CHECK(during_fetch == NULL && sources[0].fetches == 1);
    CHECK(install_attempts == 0 && !deadline_present);
    check_unchanged();
    check_retry_delays(0);
    finish_case();

    reset_case();
    package_t entry = setup_update();
    app_update_start();
    install_problem = "Device busy.";
    install_failures = 1;
    during_delay = reenable_while_running;
    run_due();
    /* OpenAPI daily checks; app_install.h retains the selected installed ID through a retry. */
    CHECK_STR(stored[0].version, "0.3.0");
    CHECK(deadline_present && deadline_at - elapsed_ms == 86400000);
    check_record(0, 0, &entry, 714);
    check_record(1, 0, &entry, 714);
    check_retry_delays(1);
    finish_case();
}

static void test_caller_owned_stream(void)
{
    reset_case();
    const char            *wanted[] = { "clock" };
    catalog_stream_t       stream;
    catalog_stream_entry_t entries[1];
    const char             document[] = "{\"catalog\":1,\"apps\":[]}";
    /* catalog_stream.h: caller-owned storage, no allocations; the fake must
     * accept stack storage just as the real parser does. */
    CHECK(catalog_stream_init(&stream, wanted, 1, entries));
    fetch_active = true;
    CHECK(catalog_stream_feed(&stream, document, sizeof document - 1));
    fetch_active = false;
    CHECK(catalog_stream_finish(&stream));
    CHECK(!entries[0].found);
    finish_case();
}

static void test_faults(void)
{
    for (int fault = 0; fault < 3; fault++) {
        reset_case();
        setup_update();
        fail_init = fault == 0;
        fail_feed = fault == 1;
        fail_finish = fault == 2;
        run_due();
        /* catalog_stream.h: results may be used only after a successful finish. */
        check_unchanged();
        CHECK(fault == 0 ? init_failed : fault == 1 ? feed_failed : finish_failed);
        finish_case();
    }
    for (int malformed = 0; malformed < 2; malformed++) {
        reset_case();
        setup_update();
        if (malformed == 0) {
            sources[0].length--;
        } else {
            sources[0].body[0] = '!';
        }
        run_due();
        /* catalog_stream.h: a broken/truncated index can populate results but must not install. */
        check_unchanged();
        finish_case();
    }

    reset_case();
    setup_update();
    run_due();
    int allocation_total = allocation_attempt;
    finish_case();
    for (int index = 1; index <= allocation_total; index++) {
        reset_case();
        setup_update();
        allocation_fail_at = index;
        run_due();
        /* json_tree.h allocation failure returns NULL; a failed preparation must leave package intact. */
        CHECK(allocation_failed);
        check_unchanged();
        finish_case();
    }

    for (int fault = 0; fault < 3; fault++) {
        reset_case();
        setup_update();
        settings_save_app_update_time(1799999999);
        if (fault == 0) {
            nvs_fake_faults.open = ESP_FAIL;
        } else if (fault == 1) {
            nvs_fake_faults.sets_before_full = 0;
        } else {
            /* settings.h returns success/failure without a persistence guarantee
             * on failure. Inject at that boundary, not IDF's infallible commit. */
            fail_save_time = true;
        }
        int saves_before = save_time_calls;
        run_due();
        nvs_fake_faults.open = ESP_OK;
        nvs_fake_faults.sets_before_full = -1;
        /* settings.h requests last-attempt UTC seconds and reports failure;
         * OpenAPI daily checking continues without assuming any persisted value. */
        CHECK(save_time_calls == saves_before + 1);
        CHECK(requested_save_time == 1800000000u);
        CHECK(save_time_failures == 1);
        CHECK_STR(stored[0].version, "0.3.0");
        CHECK(deadline_present && deadline_at - elapsed_ms == 86400000);
        finish_case();
    }
    reset_case();
    setup_update();
    fail_task = true;
    app_update_is_due();
    /* app_update.h: failed creation leaves the worker available for another due event. */
    CHECK(pending_tasks() == 0 && current_task == NULL);
    CHECK(settings_load_app_update_time() == 0);
    fail_task = false;
    run_due();
    CHECK_STR(stored[0].version, "0.3.0");
    finish_case();

    for (int phase = 0; phase < 4; phase++) {
        reset_case();
        setup_update();
        fail_deadline = true;
        if (phase == 0) {
            app_update_start();
        } else if (phase == 1) {
            fail_task = true;
            app_update_is_due();
            fail_task = false;
        } else if (phase == 2) {
            run_due();
        } else {
            set_enabled(false);
            app_update_start();
            set_enabled(true);
        }
        /* deadlines.h false leaves no deadline; no resources or installed package are lost. */
        CHECK(deadline_failures > 0 && !deadline_present && pending_tasks() == 0);
        fail_deadline = false;
        app_update_is_due();
        run_worker();
        CHECK_STR(stored[0].version, "0.3.0");
        CHECK(deadline_present);
        finish_case();
    }
}

int main(int argc, char **argv)
{
    /* Preserve the failing check even if a later ownership assertion aborts a mutation run. */
    setbuf(stdout, NULL);
    void (*const cases[])(void) = { test_schedule,
                                    test_selection,
                                    test_installer_policy_refusal,
                                    test_installed_ids,
                                    test_file_name_limits,
                                    test_sources_and_authors,
                                    test_overlapping_sources,
                                    test_mixed_applications,
                                    test_capacity,
                                    test_file_size_limits,
                                    test_retries,
                                    test_partial_catalog_retry,
                                    test_install_commit_refusal,
                                    test_completion_handoff,
                                    test_unsigned_timestamps,
                                    test_wait_and_disable,
                                    test_faults,
                                    test_caller_owned_stream };
    bool reverse = argc > 1 && strcmp(argv[1], "reverse") == 0;
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        size_t index = reverse ? sizeof cases / sizeof cases[0] - 1 - i : i;
        cases[index]();
    }
    REPORT();
}
