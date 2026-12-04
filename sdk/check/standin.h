/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * The stand-in host: every call of sdk/host_api.h an application may import
 * (the system API apart), implemented for the build machine. An application's
 * C is compiled as it is, with sanitizers, and its handlers are called directly.
 *
 * It is an independent implementation of the contract, not the firmware's code.
 * The store, session, clock, timers, alarms, files and answer delivery follow the
 * contract. Drawing calls draw nothing and record the request; text is measured
 * as Departure Mono. The pixels are the simulator's (tools/perinkpheral sim-test).
 *
 * Users: the capability checks (checks.c), which know nothing of the application,
 * and an application's own tests, which include its source, call its handlers and
 * read standin().
 *
 * Time and delivery are manual: the clock moves only through standin_pass(),
 * timers and answers arrive when the test fires or cuts them.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "host_api.h"

/* ---- The application's manifest and the files kept beside it ---- */

#define STANDIN_SETTING_PLAIN 0
#define STANDIN_SETTING_USERS 1 /* "url" and "link": kv_set is refused */
#define STANDIN_SETTING_LIST  2

typedef struct {
    const char *key;
    int32_t     kind;
    const char *otherwise; /* the manifest's default, a list's items with line breaks; NULL: none */
    const char *longest;   /* a value as long as the setting can hold, for the store's check */
    bool        required;  /* "required": true - the host says "Not set up" while it has no value */
} standin_setting_t;

typedef struct {
    const char        *url;   /* as the manifest writes it, {{key}} in it; NULL: a refresh poll */
    const char *const *picks; /* NULL: the answer is handed on in pieces */
    int32_t            pick_count;
    const char        *each;    /* the list setting it is asked over, or NULL */
    const char        *prefix;  /* the items it claims, or NULL */
    const char        *headers; /* the manifest's, as lines "Name: value", or NULL */
    int32_t            method;  /* HOST_HTTP_*, GET when zero */
    const char        *body;    /* template, or NULL */
    int                format_policy;
    bool               manual;
} standin_poll_t;

typedef struct {
    const char *key, *value;
} standin_pair_t;

/* A canned answer for an address, as the simulator's mocks. An address ending in '*'
 * matches every address that begins with the rest. */
typedef struct {
    const char           *address;
    int32_t               status;
    const char           *file; /* the body's file, or NULL when `body` is it */
    const char           *body;
    const standin_pair_t *headers; /* repeated fields in arrival order */
    int32_t               header_count;
} standin_answer_t;

typedef struct {
    int32_t     answer_index;
    const char *kind, *file;
    bool        is_valid; /* exact alternate response declared by the application */
} standin_mutation_t;

typedef struct {
    const char *name; /* on the device */
    const char *file; /* on this computer */
} standin_file_t;

/* From `at` on, the zone's offset is `offset`: the changes of its rules, written by the tools. */
typedef struct {
    int64_t at;
    int32_t offset;
} standin_zone_change_t;

typedef struct {
    const char                  *name;
    int32_t                      offset;
    const standin_zone_change_t *changes;
    int32_t                      count;
} standin_zone_t;

typedef struct {
    int64_t           now, event;
    const char       *presses;
    host_local_time_t local; /* year != 0: floating calendar time instead of an absolute instant */
} standin_clock_probe_t;

typedef struct {
    const char              *name;
    bool                     is_fullscreen, writes_files;
    const standin_setting_t *settings;
    int32_t                  setting_count;
    int                      format_policy;
    const standin_poll_t    *polls;
    int32_t                  poll_count;
    const char *const       *hosts;
    int32_t                  host_count;
    uint32_t                 intents; /* a bit a HOST_INTENT_* */
    const standin_file_t    *files;   /* the package's `files` folder */
    int32_t                  file_count;
    const char *const       *certificates;
    int32_t                  certificate_count;
    /* test/check.json beside the application: where and when it is checked. */
    int64_t                      at;
    int32_t                      zone_offset; /* before the first change */
    const standin_zone_change_t *zone_changes;
    int32_t                      zone_change_count;
    const standin_pair_t        *store;
    int32_t                      store_count;
    const standin_answer_t      *answers;
    int32_t                      answer_count;
    const char
        *request_presses; /* once before answers or background preparation; draw between UODBuodb presses */
    const standin_mutation_t    *mutations;
    int32_t                      mutation_count;
    const standin_pair_t        *exceptions;
    int32_t                      exception_count;
    const char *const           *failure_text;
    int32_t                      failure_text_count;
    const standin_zone_t        *zones;
    int32_t                      zone_count;
    const standin_clock_probe_t *clock_probes;
    int32_t                      clock_probe_count;
} standin_subject_t;

/* Generated by the tools for every program linked with the stand-in. */
extern const standin_subject_t standin_subject;

/* The application's handlers; NULL for one it does not export. The tools fill them
 * for the checks; an application's test sets those the stand-in is to call. */
typedef struct {
    void (*on_load)(void);
    void (*on_focus)(void);
    void (*on_blur)(void);
    void (*on_terminate)(void);
    void (*on_installed)(void);
    void (*on_updated)(void);
    void (*on_settings)(void);
    void (*on_intent)(int32_t intent);
    void (*on_back)(void);
    void (*on_button)(int32_t event);
    void (*on_timer)(int32_t id);
    void (*on_alarm)(int32_t id);
    void (*on_draw)(void);
    void (*on_document)(int32_t request, int32_t format, int32_t status, int32_t length);
    void (*on_data)(int32_t request, const uint8_t *data, int32_t length, int32_t flags, int32_t http_status);
    void (*on_picked)(int32_t request, int32_t http_status);
} standin_handlers_t;
extern standin_handlers_t standin_handlers;

/* ---- Host state ---- */

#define STANDIN_STORE_VALUES    32
#define STANDIN_FILES           24 /* the package's files and what it writes: 16 blocks and 8 */
#define STANDIN_FILE_BYTES      HOST_FILES_MAX
#define STANDIN_MARKS           64
#define STANDIN_NOTE_BYTES      200
#define STANDIN_NOTES           16
#define STANDIN_NOTICES         4
#define STANDIN_URL_BYTES       512
#define STANDIN_DRAW_TEXT_BYTES 8192

/* Injected write failures: fail before mutation, commit then fail, or copy a prefix
 * of a file write then fail. KV always retains a complete old or new value. */
#define STANDIN_WRITE_REFUSE  0
#define STANDIN_WRITE_COMMIT  1
#define STANDIN_WRITE_PARTIAL 2

#define STANDIN_ALARM_NONE  0
#define STANDIN_ALARM_IN    1 /* alarm_set: by the uptime */
#define STANDIN_ALARM_AT    2 /* alarm_set_at: by the clock */
#define STANDIN_ALARM_EVERY 3

typedef struct {
    char    key[HOST_KV_KEY_MAX + 1];
    bool    is_stored;
    int32_t length;
    uint8_t value[HOST_KV_VALUE_MAX];
} standin_value_t;

typedef struct {
    char    name[HOST_FILE_NAME_MAX + 1];
    bool    is_stored;
    int32_t size;
    uint8_t bytes[STANDIN_FILE_BYTES];
} standin_stored_file_t;

typedef struct {
    int32_t kind;
    int64_t due_uptime_ms; /* IN and EVERY */
    int64_t at;            /* AT */
    int32_t every;
    int32_t first_in; /* EVERY: as alarm_set_every() was given it, 0 for a whole period */
} standin_alarm_t;

typedef struct {
    int32_t tag, method;
    char    url[STANDIN_URL_BYTES];
    char    headers[HOST_HTTP_HEADERS_MAX + 1];
    int32_t headers_length;
    uint8_t body[HOST_HTTP_BODY_MAX + 1];
    int32_t body_length;
} standin_request_t;

typedef struct {
    /* The clock. Set by standin_clock(), moved by standin_pass(). */
    int64_t  now; /* Unix seconds; 0: the device does not know the time */
    int32_t  zone_offset;
    int64_t  uptime_ms;
    uint32_t boot_id;
    int64_t  clock_ms_part; /* of the second the clock is in */

    /* The store and the files, with the device's accounting. */
    standin_value_t       values[STANDIN_STORE_VALUES];
    standin_stored_file_t files[STANDIN_FILES];
    int32_t               refuse_notices, refused_notices, notice_attempts;
    int32_t               refuse_alarms, refused_alarms, alarm_attempts;
    int32_t  external_repeating_alarms; /* 0..HOST_ALARM_REPEATING_MAX slots owned by other applications */
    bool     refuse_receipts;           /* refuse writes only after an accepted notification */
    int32_t  active_zone;               /* 0: configured zone; otherwise subject.zones[index - 1] */
    int32_t  mutation_deliveries;
    bool     monitor_backoff;
    int32_t  rate_limits;
    uint32_t oneshots_delivered;
    int64_t  retry_until_ms;
    int32_t  early_requests;
    char     draw_text[STANDIN_DRAW_TEXT_BYTES]; /* visible text, in drawing order, separated by newlines */
    bool     visible_failure;                    /* ui_draw_reason() drew an error */
    int32_t  refuse_reads, refused_reads;        /* HOST_ERR_FAILED: KV/file census/size/read failure */
    int32_t  refuse_restore_reads; /* KV/file size/read failure, independent of quota accounting */
    int32_t  failed_read_bytes;    /* file_read may copy this prefix before failing */
    int32_t  refuse_intervals, refused_intervals; /* failed poll-interval persistence, no change */
    int32_t  write_failure_mode; /* STANDIN_WRITE_*; controls mutation before refuse_writes */
    int32_t  refuse_writes;      /* a HOST_ERR_*: every write of the store and the files answers it */
    int32_t  store_writes;       /* kv_set calls the store took */
    int32_t  store_changes;      /* those that changed what it holds: the device's store writes the flash
                                for no other (NVS compares first) */
    int32_t  file_writes;
    int32_t  refused_writes; /* answered with an error: the limits, or refuse_writes */
    int32_t  handler_writes; /* attempts since the handler began */
    int32_t  most_handler_writes;
    char     refused_what[STANDIN_NOTE_BYTES];  /* the first write the limits refused */
    char     refused_timer[STANDIN_NOTE_BYTES]; /* the first timer or alarm the device refuses */

    /* The session: kept while the application is in the stack. */
    uint8_t session[HOST_SESSION_MAX];
    int32_t session_length;
    bool    session_is_closed;
    bool is_closing_scene; /* retain the attachment through blur and termination without recursive closure */
    bool inversion_was_set;
    bool session_inverted; /* the screen's inversion, kept with the session */

    /* Where the instance is. */
    bool        is_new, is_update_pending; /* consumed before the corresponding callback */
    int32_t     refuse_lifecycle_reads, refuse_lifecycle_writes; /* leave notification pending */
    bool        is_loaded, is_loading, is_on_screen, is_session_writable, is_drawing, is_delivering;
    const char *handler; /* the one running, for what is said of a fault */

    /* Timers of the instance on the screen, alarms of the application. */
    int64_t         timer_due_ms[HOST_TIMER_COUNT]; /* by the uptime; 0: not set */
    int32_t         timer_sets;                     /* timer_set() calls the host took */
    standin_alarm_t alarms[HOST_ALARM_COUNT];

    /* What the handlers left for when they return. */
    int32_t       redraws, redraw_flags;
    bool          is_leaving, wants_screen, is_inverted;
    int32_t       notices;
    host_notice_t last_notice;
    host_notice_t pending_notices[STANDIN_NOTICES];
    int32_t       pending_notice_count; /* retained occupancy; notices is cumulative acceptance */
    uint32_t      question, shown_question, next_question, ok_question;
    int32_t       question_flags;
    bool          question_dirty;
    char          header_text[2][HOST_HEADER_TEXT_MAX + 1];
    char          status_text[2][HOST_STATUS_TEXT_MAX + 1];
    int32_t       status_icon[2];
    int32_t       logs, error_logs;
    uint64_t      diagnostics; /* hash of log records */
    char          last_log[HOST_LOG_TEXT_MAX + 1];

    /* The network. */
    standin_request_t requests[HOST_HTTP_PENDING_MAX];
    int32_t           request_count;
    int32_t           refuse_requests;           /* a HOST_ERR_*: http_send answers it */
    int32_t           refused_requests;          /* injected admission failures */
    char    refused_request[STANDIN_NOTE_BYTES]; /* the first request the device refuses for what it asks */
    int32_t handler_requests, handler_request_bytes; /* queued since the handler began */
    int32_t sends;
    int32_t polls_run[4]; /* accepted poll_run calls; these do not start transport */
    bool    poll_pending[4];
    bool    poll_network_failed[4];
    int64_t poll_ready_at_ms[4];
    int64_t poll_run_accepted_ms;
    int64_t poll_cooldown_until_ms;
    int32_t poll_interval[4];
    int32_t answer_item;

    /* Drawing: what the frame was made of, not its pixels. */
    uint64_t picture;       /* of the last app_on_draw() */
    int32_t  draw_calls;    /* in it */
    int32_t  draws;         /* frames drawn */
    int32_t  refused_draws; /* drawing calls the host answered with an error, in a frame */
    char     refused_draw[STANDIN_NOTE_BYTES];
    int32_t  stray_draws; /* drawing calls outside app_on_draw() */
    char     stray_draw[STANDIN_NOTE_BYTES];

    /* A run started by standin_live() leaves its results here for who ran it. */
    uint64_t marks[STANDIN_MARKS];
    char     notes[STANDIN_NOTES][STANDIN_NOTE_BYTES];
    int32_t  note_count;
} standin_t;

/* The host state: one per program, shared with forked runs. */
standin_t *standin(void);

/* Resets to a fresh install: empty store, the package's files, no session, clock at the subject's `at`. */
void standin_reset(void);

/* ---- Environment ---- */

void    standin_clock(int64_t unix_time);   /* the clock is set; no intent is delivered */
void    standin_pass(int64_t milliseconds); /* time goes by: the uptime and, when known, the clock */
void    standin_restart(void);              /* another boot: uptime 0, no alarms, no session, no requests */
void    standin_refuse_session(int32_t error);
int32_t standin_refused_sessions(void);
bool    standin_session_failure_reported(void);
void    standin_forget_session(void); /* the application left the stack */

/* Raw fixture injection: no validation of setting type, writable ownership,
 * printable text, destination changes or secret clearing. NULL removes it;
 * empty text stores an empty value and overrides a manifest default. */
void standin_set(const char *key, const char *text);
/* What is stored under the key, or NULL; a default is not stored. */
const uint8_t *standin_value(const char *key, int32_t *length);
int32_t        standin_store_bytes(void); /* as the device counts them */
void           standin_file_put(const char *name, const void *bytes, int32_t size);
const uint8_t *standin_file(const char *name, int32_t *size);

/* Pending timers and alarms as bits of their ids; the time left of one. */
uint32_t standin_timers(void);
uint32_t standin_alarms(void);
int32_t  standin_timer_left(int32_t id); /* milliseconds; 0: not set */
int64_t  standin_alarm_left(int32_t id); /* seconds; 0: not set */
bool     standin_alarm_due(int32_t id);  /* set, and its time has come */

/* The address poll `poll` asks for item `item` of its list (-1: it has
 * none): {{key}} filled from the store. False for missing values, invalid
 * input or expansion limits; stored empty values participate in expansion. */
bool standin_poll_url(int32_t poll, int32_t item, char *url, int32_t capacity);
/* The same for an address a request of the application's own was sent to. */
bool standin_fill_url(const char *written, char *url, int32_t capacity);
/* Which settings have no value (saved empty, or never saved and without a default), as the
 * firmware's APP_SETTINGS_* bits: 1 when any has none, with 2 when one of them is required. */
#define STANDIN_SOME_UNSET     1
#define STANDIN_REQUIRED_UNSET 2
int32_t standin_unset_settings(void);
/* Whether the manifest's "hosts" lets a request of the application's own go to the address: a
 * URL of http_send(), or the "tcp://host:port" of raw_tcp_send(). */
bool standin_url_allowed(const char *url);
/* "tcp://host:port" and nothing more. */
bool standin_is_tcp_address(const char *address);
bool standin_has_tcp_scheme(const char *address);
/* The method of a queued TCP exchange: its address is in `url`, its bytes in `body`. */
#define STANDIN_METHOD_TCP 1000
/* Whether every value of a queued request's headers can be filled now. */
bool standin_headers_ready(const standin_request_t *request);
/* Readiness includes a poll's headers and body, expanded with the same item. */
bool standin_poll_ready(int32_t poll, int32_t item);
/* A capability round supplies an ordinary trigger for periodic polls only.
 * Explicit pending work coalesces and waits for throttling/cooldown. */
bool standin_poll_take(int32_t poll);
bool standin_header_lines_ready(const char *headers, int32_t length);
/* How many items a poll with "each" is asked for; -1 for a poll without. */
int32_t standin_poll_items(int32_t poll);
/* Whether the list a poll with "each" is asked over has no item at all: the device asks it once
 * then, with no item; normal URL/header/body expansion decides readiness. */
bool standin_poll_list_is_empty(int32_t poll);
/* Item `index` of those the poll claims: its number in the list, or -1. */
int32_t standin_poll_item(int32_t poll, int32_t index);

/* ---- Handler calls ----
 *
 * Each call has the device's three-second limit; a handler still running then
 * stops the program. A missing handler is skipped. */

void standin_load(
    void); /* a new instance: app_on_load(), and app_on_installed() the first time since standin_reset() */
void standin_focus(void);           /* it has the screen: app_on_focus() */
void standin_leave(void);           /* app_on_blur(), app_on_terminate(); its timers stop */
void standin_terminate(void);       /* an instance loaded off the screen ends */
void standin_press(int32_t button); /* KEYDOWN, KEYUP, PRESSED; BACK as the device takes it */
void standin_button_event(int32_t button, int32_t action); /* one raw/interpreted event; no draw */
void standin_long_press(int32_t button); /* KEYDOWN, LONG_PRESSED, KEYUP; BACK: KEYDOWN only */
void standin_timer(int32_t id);          /* app_on_timer(), the timer no longer waiting */
void standin_alarm(int32_t id);
void standin_intent(int32_t intent); /* when the manifest asks for it */
void standin_settings(void);
/* Clear the old package's requests, alarms, retained status and scene/session
 * before loading its replacement. KV/files and persistent poll overrides stay.
 * The next successful load consumes the update marker before app_on_updated(). */
void        standin_prepare_update(void);
uint64_t    standin_draw(void);           /* app_on_draw(): what the frame was made of */
void        standin_notice_dismiss(void); /* dismiss the oldest retained notice, if any */
void        standin_notices_clear(void);
const char *standin_header_text(int32_t side, int32_t *icon); /* effective visible application text */
uint64_t    standin_screen(uint64_t frame); /* the frame with the header and the inversion around it */

/* ---- Answers ---- */

#define STANDIN_WHOLE  0 /* every piece, the last with HOST_DATA_LAST */
#define STANDIN_CUT    1 /* the first half and no more: an answer that just stops */
#define STANDIN_FAILED 2 /* the first half, then HOST_DATA_FAILED with `failure` */

/* Headers for the next standin_data()/standin_picked() delivery only. Names
 * and values must remain valid until that call; NULL/0 supplies no headers.
 * Storage and metadata parsing use the firmware's rules. */
/* Method of the next response. Defaults to the manifest poll method or GET for
 * a raw fixture. Set it from the dequeued request before background loading. */
void standin_answer_method(int32_t method);
void standin_answer_headers(const standin_pair_t *headers, int32_t count);
/* The next standin_data() delivery is the answer of a TCP exchange: status 0, no headers, and
 * raw whatever format the manifest names. */
void standin_answer_exchange(void);

/* An answer in pieces of `piece` bytes through app_data_buffer() and
 * app_on_data(). A negative `status` is a request that failed: one call,
 * HOST_DATA_FAILED, no data. */
void standin_data(int32_t request, int32_t item, int32_t status, const void *body, int32_t length,
                  int32_t piece, int32_t ending, int32_t failure);
/* An answer to a poll with "pick": read by the SDK's picker, app_on_picked(). */
void standin_picked(int32_t poll, int32_t item, int32_t status, const void *body, int32_t length);
/* A refresh poll (one without "url") is due: app_on_data() with no data, both ends of an answer
 * and status 0. The application makes its own requests. */
void standin_refresh(int32_t poll);

/* ---- Runs ----
 *
 * A new instance starts with the module's initial memory. `run` executes in a
 * fork taken before any handler ran and shares standin() with the parent. Returns
 * false when it ended by a fault, a sanitizer finding or a handler that did not
 * return; standin_fault() then says which. */
bool        standin_live(void (*run)(void *context), void *context);
const char *standin_fault(void);
/* As standin_live(), with everything the run did to the host undone except its marks and notes. */
bool standin_try(void (*run)(void *context), void *context);
void standin_note(const char *format, ...) __attribute__((format(printf, 1, 2)));
