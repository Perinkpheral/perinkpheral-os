/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "priorities.h"
#include "poller.h"
#include "settings.h"

#include <stdlib.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"

#include "app_manifest.h"
#include "app_store.h"
#include "app_kv.h"
#include "deadlines.h"
#include "events.h"
#include "host.h"
#include "host_api.h"
#include "launcher.h"
#include "request_queue.h"
#include "memory.h"
#include "poll_schedule.h"
#include "poll_round.h"
#include "poll_cooldown.h"
#include "poll_memory.h"
#include "poller_net.h"
#include "poller_task.h"
#include "fetch_job.h"
#include "power.h"
#include "storage.h"
#include "text_template.h"
#include "wifi.h"
#include "units.h"

/* The task, deadlines, radio and public API of the poller. Pure modules keep the
 * schedule, list rounds, cooldowns, memory checks and request queue. fetch_job.c owns
 * catalog and install downloads; poller_net.c prepares requests, poller_session.c owns
 * HTTP and poller_deliver.c delivers answers. All network work runs on this task. The
 * task sleeps until woken; rechecks are deadlines too. */

static const char *TAG = "poller";

#define TASK_STACK_BYTES STACK_POLLER
#define TASK_PRIORITY    PRIORITY_BACKGROUND
#define RADIO_WAIT_MS    20000 /* wait for the network to join before the radio is released */
#define NO_APP           0     /* no application has this id */

static poll_schedule_t s_schedule;
/* The poller's own copy of the installed applications, so it never reads a list another
 * task is rewriting. Applications are identified by id. */
typedef struct {
    char     name[APP_NAME_MAX + 1];
    uint32_t id;
    int      poll_count;
    uint32_t poll_every_s[APP_POLLS_MAX];
    uint8_t  manual_polls;
    uint8_t  refresh_polls;
    bool     has_required_settings;
    uint8_t  failures;    /* recovery steps taken since the last answer */
    int64_t  recovery_ms; /* uptime of the step under way; its failures take no other step */
    char     poll_every_key[APP_POLLS_MAX][MANIFEST_SETTING_KEY_MAX + 1];
} known_app_t;
static known_app_t s_known[LAUNCHER_INSTALLED_MAX];
static uint32_t    user_interval_seconds(const known_app_t *known, int poll);
static int         s_known_count;
/* Server cooldowns, per installed application id, valid for this boot. */
static poll_cooldown_t s_cooldowns[POLL_COOLDOWN_MAX];
_Static_assert(POLL_COOLDOWN_MAX == LAUNCHER_INSTALLED_MAX, "every application may have a cooldown");
/* Guards the schedule, which other tasks change too (poll requests, settings saves). */
static SemaphoreHandle_t s_lock;
static TaskHandle_t      s_task;

void poller_task_lock(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
}

void poller_task_unlock(void)
{
    xSemaphoreGive(s_lock);
}

/* Monotonic clock for elapsed time, not for due times. */
static int64_t uptime_ms(void)
{
    return esp_timer_get_time() / US_PER_MS;
}

bool poller_task_is_started(void)
{
    return s_lock != NULL;
}

/* Wakes the task. Any task. */
void poller_task_wake(void)
{
    if (s_task != NULL) {
        xTaskNotifyGive(s_task);
    }
}

void poller_check(void)
{
    poller_task_wake();
}

/* Answers are delivered by the main event loop: the poller asks for it and waits, because
 * the data belongs to the poller and is valid only that long. */
typedef struct {
    const char           *app_name;
    const app_delivery_t *delivery;
    bool                  is_rest_wanted;
    bool                  is_lost;
} delivery_call_t;

/* Id of the application whose request is under way. An application updated meanwhile
 * has another id and the same name, and must not receive the answer meant for the old
 * version. One request at a time, so one is enough. */
static uint32_t s_answering_app;
static bool     s_answer_invalidated;
static bool     s_answering_poll;
static bool     s_answer_throttled;
/* What became of the request under way; touched by the task only. `status` is the HTTP status
 * or HOST_FAILED_* of its end, 0 while it has none. `is_told`: an instance received that end.
 * `is_lost`: a delivery found no instance to take it. */
static struct {
    int  status;
    bool is_told;
    bool is_lost;
} s_outcome;

/* List rounds; touched by the task only. */
static poll_rounds_t s_rounds;

/* Starts the active request. Requires the poller lock, which also covers invalidation. */
static void begin_answer_locked(uint32_t app, bool is_poll)
{
    s_answering_app = app;
    s_answer_invalidated = false;
    s_answering_poll = is_poll;
    s_answer_throttled = false;
    s_outcome.status = 0;
    s_outcome.is_told = false;
    s_outcome.is_lost = false;
}

static void deliver_in_host_loop(void *argument)
{
    delivery_call_t      *call = argument;
    const app_manifest_t *app = launcher_find(call->app_name);
    poller_task_lock();
    bool current = app != NULL && app->id == s_answering_app && !s_answer_invalidated;
    poller_task_unlock();
    call->is_rest_wanted = current && host_deliver(call->app_name, call->delivery);
    call->is_lost = current && host_delivery_was_lost();
}

static bool deliver_to_app(const char *app_name, const app_delivery_t *delivery)
{
    delivery_call_t call = { .app_name = app_name, .delivery = delivery };
    events_call_blocking(deliver_in_host_loop, &call);
    /* The end of an answer: its values, its last piece, a failure, or a refusal decided by its
     * headers. The closing of an answer nobody takes is no end of its own. */
    bool is_piece = delivery->kind == APP_DELIVERY_PIECE;
    bool is_end = delivery->kind == APP_DELIVERY_VALUES || delivery->kind == APP_DELIVERY_POLL_FAILED ||
                  (is_piece && (delivery->flags & (HOST_DATA_LAST | HOST_DATA_FAILED)) != 0) ||
                  (is_piece && delivery->headers_only && !call.is_rest_wanted && !call.is_lost);
    if (delivery->is_closing) {
        return call.is_rest_wanted;
    }
    if (call.is_lost) {
        s_outcome.is_lost = true;
    }
    if (is_end) {
        s_outcome.status = delivery->http_status;
        s_outcome.is_told = !call.is_lost;
    }
    return call.is_rest_wanted;
}

/* Requires the poller lock. One cooldown covers all polls of an application, scheduled
 * independently or in a list round. */
static int64_t cooldown_left_ms(uint32_t app)
{
    return poll_cooldown_left_ms(s_cooldowns, app, uptime_ms());
}

/* Requires the poller lock. */
static known_app_t *known_locked(uint32_t app)
{
    for (int i = 0; i < s_known_count; i++) {
        if (s_known[i].id == app) {
            return &s_known[i];
        }
    }
    return NULL;
}

/* Takes what became of a request of the application: an answer ends its row of failures, a
 * failure worth repeating brings its automatic polls forward by the next recovery step, a
 * lost connection leaves them to the reconnection. An answer cut short counts as a failure.
 * Never sooner than the power-saving floor or a server's cooldown. Requires the poller lock. */
static void settle_outcome_locked(uint32_t app, int status, bool is_interrupted, bool is_exchange_told)
{
    known_app_t *known = known_locked(app);
    if (known == NULL) {
        return;
    }
    /* A TCP exchange that was told to its end has status 0: an answer, not silence. */
    poll_outcome_t outcome = is_interrupted     ? POLL_OUTCOME_RETRY
                             : is_exchange_told ? poll_exchange_outcome(status)
                                                : poll_recovery_outcome(status);
    if (outcome == POLL_OUTCOME_OK) {
        known->failures = 0;
        known->recovery_ms = 0;
        return;
    }
    bool is_offline = !is_interrupted && status == HOST_FAILED_NO_NETWORK;
    if (outcome != POLL_OUTCOME_RETRY && !is_offline) {
        return;
    }
    int64_t delay_ms = 0;
    int64_t now_ms = uptime_ms();
    if (!is_offline && now_ms < known->recovery_ms) {
        /* Several requests of one round failed: one step for all. */
        delay_ms = known->recovery_ms - now_ms;
    } else if (!is_offline) {
        delay_ms = poll_recovery_delay_ms(known->failures);
        if (delay_ms == 0) {
            return; /* the steps are spent: the polls keep their pace */
        }
        known->failures++;
        if (delay_ms < s_schedule.floor_ms) {
            delay_ms = s_schedule.floor_ms;
        }
        int64_t cooldown_ms = cooldown_left_ms(app);
        if (delay_ms < cooldown_ms) {
            delay_ms = cooldown_ms;
        }
        known->recovery_ms = now_ms + delay_ms;
    }
    for (int poll = 0; poll < known->poll_count; poll++) {
        if ((known->manual_polls & (1u << poll)) != 0) {
            continue;
        }
        if (is_offline) {
            poll_schedule_network_failed(&s_schedule, (int)app, poll);
        } else if (!poll_schedule_is_wanted(&s_schedule, (int)app, poll) &&
                   deadlines_left_ms(DEADLINE_POLL, app, poll) > delay_ms) {
            /* Only brought forward: a poll due sooner, or deferred by its own deadline, stays. */
            deadlines_set_in(DEADLINE_POLL, app, poll, delay_ms);
        }
    }
}

static void set_retry_after(int seconds)
{
    poller_task_lock();
    int64_t now_ms = uptime_ms();
    bool    installed = false;
    for (int i = 0; i < s_known_count; i++) {
        if (s_known[i].id == s_answering_app) {
            installed = true;
            break;
        }
    }
    if (installed && s_answering_poll) {
        s_answer_throttled = true;
        poll_rounds_throttled(&s_rounds, (int)s_answering_app);
    }
    if (installed && s_answering_poll) {
        poll_cooldown_set(s_cooldowns, s_answering_app, seconds, now_ms);
    }
    poller_task_unlock();
}

static bool answer_was_delivered(void)
{
    return s_outcome.is_told && !s_outcome.is_lost;
}

static const poller_net_host_t NET_HOST = {
    .deliver = deliver_to_app,
    .retry_after = set_retry_after,
    .answer_was_delivered = answer_was_delivered,
};

/* Returns the id of the installed application by name, NO_APP for none. Requires the lock. */
static int id_of_locked(const char *app_name)
{
    for (int i = 0; i < s_known_count; i++) {
        if (strcmp(s_known[i].name, app_name) == 0) {
            return (int)s_known[i].id;
        }
    }
    return NO_APP;
}

/* Copies the name of the application with the id; false when it is no longer installed.
 * Requires the lock. */
static bool name_of(int app, char name[APP_NAME_MAX + 1])
{
    for (int i = 0; i < s_known_count; i++) {
        if ((int)s_known[i].id == app) {
            strcpy(name, s_known[i].name);
            return true;
        }
    }
    return false;
}

static int app_id_of(const char *app_name)
{
    if (s_lock == NULL) {
        return NO_APP; /* before the poller started: nothing is scheduled */
    }
    poller_task_lock();
    int app = id_of_locked(app_name);
    poller_task_unlock();
    return app;
}

#define NEVER INT64_MAX

/* Delay to the nearest recheck requested before the next rest; task only. */
static int64_t s_recheck_in_ms;

void poller_task_recheck(int64_t milliseconds)
{
    if (milliseconds < s_recheck_in_ms) {
        s_recheck_in_ms = milliseconds > 0 ? milliseconds : 0;
    }
}

/* The task sleeps with nothing to return to. */
static volatile bool s_is_resting;

/* Sleeps until the task is woken or the requested recheck time comes. */
void poller_task_rest(void)
{
    int64_t connection_ms = poller_net_connection_left_ms();
    if (connection_ms >= 0) {
        poller_task_recheck(connection_ms);
    }
    TickType_t timeout = portMAX_DELAY;
    if (s_recheck_in_ms == NEVER) {
        deadlines_cancel(DEADLINE_POLLER_CHECK, 0, 0);
    } else if (!deadlines_set_in(DEADLINE_POLLER_CHECK, 0, 0, s_recheck_in_ms)) {
        /* Keep the recheck bounded even when the deadline table is full. */
        timeout = pdMS_TO_TICKS(s_recheck_in_ms);
        if (timeout == 0) {
            timeout = 1;
        }
    }
    s_is_resting = s_recheck_in_ms == NEVER;
    power_work_end();
    ulTaskNotifyTake(pdTRUE, timeout);
    power_work_begin();
    s_is_resting = false;
}

/* Requests made by applications, see request_queue.h. Requires the lock. */
static request_queue_t s_queue;
_Static_assert(LAUNCHER_INSTALLED_MAX <= REQUEST_QUEUE_APPS, "every application may have requests waiting");
_Static_assert(NO_APP == REQUEST_QUEUE_NO_APP, "one way to say nobody");
_Static_assert(HOST_TCP_DATA_MAX <= HOST_HTTP_BODY_MAX, "the bytes of an exchange wait where a body does");
_Static_assert(POLL_SCHEDULE_MAX >= LAUNCHER_INSTALLED_MAX * APP_POLLS_MAX,
               "every installed poll is scheduled");

/* Makes the next queued request, or with `why_not` (a HOST_FAILED_*) answers it with
 * that instead. */
static bool run_pending_request(int why_not)
{
    /* Static: only this task makes requests, and the block is too large for its stack. */
    static struct {
        int          app;
        int          number;
        int          method;
        char         url[APP_URL_MAX + 1];
        app_header_t headers[APP_HEADERS_MAX];
        int          header_count;
        uint8_t      body[HOST_HTTP_BODY_MAX];
        int          body_length;
        int          quiet_ms;
        int          listen_ms;
    } taken;
    char app_name[APP_NAME_MAX + 1]; /* a copy: the list may change while the request runs */
    bool is_taken = false, is_installed = false;
    poller_task_lock();
    int                     slot = request_queue_next(&s_queue);
    const queued_request_t *request = request_queue_at(&s_queue, slot);
    if (request != NULL) {
        const char *at = request_queue_url(request);
        taken.app = request->app;
        taken.number = request->number;
        taken.method = request->method;
        strlcpy(taken.url, at, sizeof taken.url);
        taken.header_count = request->header_count;
        for (int i = 0; i < request->header_count; i++) {
            at = request_queue_after(at);
            strlcpy(taken.headers[i].name, at, sizeof taken.headers[i].name);
            at = request_queue_after(at);
            strlcpy(taken.headers[i].value, at, sizeof taken.headers[i].value);
        }
        at = request_queue_after(at);
        taken.body_length = request->body_length;
        memcpy(taken.body, at, (size_t)request->body_length);
        taken.quiet_ms = request->quiet_ms;
        taken.listen_ms = request->listen_ms;
        is_taken = true;
        is_installed = name_of(request->app, app_name) &&
                       request_queue_is_owned_by(request, request->app, app_name);
        begin_answer_locked((uint32_t)taken.app, false);
        request_queue_drop(&s_queue, slot, true);
    }
    poller_task_unlock();
    if (is_installed) {
        poller_ask_t ask = {
            .number = taken.number,
            .method = taken.method,
            .url = taken.url,
            .headers = taken.headers,
            .header_count = taken.header_count,
            .body = taken.body,
            .body_length = taken.body_length,
            .quiet_ms = taken.quiet_ms,
            .listen_ms = taken.listen_ms,
        };
        bool is_exchange = taken.method == APP_REQUEST_TCP;
        if (why_not != 0) {
            poller_net_report_failure(app_name, ask.number, why_not, is_exchange);
        } else {
            poller_net_request(app_name, &ask);
        }
        /* An answer that no instance received to its end is told to a new one: the application
         * always learns what became of its request. */
        int  status = s_outcome.status;
        bool is_interrupted = !s_outcome.is_told && s_outcome.is_lost;
        bool is_exchange_told = is_exchange && s_outcome.is_told;
        if (is_interrupted) {
            ESP_LOGW(TAG, "%s/%d: the answer was interrupted", app_name, ask.number);
            poller_net_report_failure(app_name, ask.number, HOST_FAILED_NO_ANSWER, is_exchange);
        }
        poller_task_lock();
        settle_outcome_locked((uint32_t)taken.app, status, is_interrupted, is_exchange_told);
        poller_task_unlock();
    }
    return is_taken;
}

int32_t poller_request(const char *app_name, const app_request_t *asked)
{
    int app = app_id_of(app_name);
    if (app == NO_APP) {
        return HOST_ERR_FAILED;
    }
    /* The address is checked against the manifest after expanding the user's server. */
    char url[APP_URL_MAX + 1];
    if (!text_template_fill_url(asked->url, poller_net_setting_of, (void *)app_name, url, sizeof url)) {
        return HOST_ERR_ARGUMENT;
    }
    char *manifest = app_store_read_manifest(STORAGE_APPS_ROOT, app_name);
    bool  allowed = manifest != NULL &&
                    app_manifest_allows_url(manifest, url, poller_net_setting_of, (void *)app_name);
    free(manifest);
    if (!allowed) {
        ESP_LOGW(TAG, "%s: a request to a host its manifest does not list", app_name);
        return HOST_ERR_ARGUMENT;
    }
    /* An exchange goes to a TCP address and an HTTP request to a URL, never the other way. */
    bool is_exchange = asked->method == APP_REQUEST_TCP;
    if (!app_manifest_address_fits(url, is_exchange)) {
        return HOST_ERR_ARGUMENT;
    }
    int32_t result = HOST_ERR_NO_SPACE;
    if (memory_has(MEMORY_FOR_A_PAGE)) {
        poller_task_lock();
        request_queue_result_t added = is_exchange
                                           ? request_queue_add_exchange(&s_queue, app, app_name, asked->tag,
                                                                        url, (const uint8_t *)asked->body,
                                                                        asked->body_length, asked->quiet_ms,
                                                                        asked->listen_ms, uptime_ms())
                                           : request_queue_add(&s_queue, app, app_name, asked->tag,
                                                               asked->method, url, asked->headers,
                                                               asked->header_count,
                                                               (const uint8_t *)asked->body,
                                                               asked->body_length, uptime_ms());
        if (added == REQUEST_QUEUE_ADDED) {
            result = HOST_OK;
        }
        poller_task_unlock();
    }
    if (result != HOST_OK) {
        /* A request the device has no room for is a failure like any other: the application's
         * automatic polls are asked again. */
        poller_task_lock();
        settle_outcome_locked((uint32_t)app, HOST_FAILED_NO_MEMORY, false, false);
        poller_task_unlock();
    }
    poller_task_wake();
    return result;
}

/* Answers a request that waited too long for the network with a failure, so the
 * application decides what to show. */
static bool fail_request_without_network(void)
{
    if (wifi_is_online()) {
        return false;
    }
    char app_name[APP_NAME_MAX + 1];
    int  number = 0;
    bool found = false, is_exchange = false;
    poller_task_lock();
    /* A request of a removed application is dropped. */
    while (!found) {
        int64_t recheck_in_ms;
        int     slot = request_queue_overdue(&s_queue, uptime_ms(), RADIO_WAIT_MS, &recheck_in_ms);
        const queued_request_t *request = request_queue_at(&s_queue, slot);
        if (request == NULL) {
            if (recheck_in_ms >= 0) {
                poller_task_recheck(recheck_in_ms);
            }
            break;
        }
        number = request->number;
        is_exchange = request->method == APP_REQUEST_TCP;
        found = name_of(request->app, app_name) && request_queue_is_owned_by(request, request->app, app_name);
        begin_answer_locked((uint32_t)request->app, false);
        request_queue_drop(&s_queue, slot, false);
    }
    poller_task_unlock();
    if (found) {
        ESP_LOGW(TAG, "%s/%d: no network", app_name, number);
        poller_net_report_failure(app_name, number, HOST_FAILED_NO_NETWORK, is_exchange);
        poller_task_lock();
        settle_outcome_locked(s_answering_app, HOST_FAILED_NO_NETWORK, false, false);
        poller_task_unlock();
    }
    return found;
}

static bool has_pending_request(void)
{
    poller_task_lock();
    bool has = !request_queue_is_empty(&s_queue);
    poller_task_unlock();
    return has;
}

bool poller_fetch(const char *url, size_t max_bytes, poller_take_fn take, void *context, int *http_status)
{
    return fetch_job_fetch(url, max_bytes, take, context, http_status);
}

#define ABANDONED_AGAIN_MS (60 * 1000)

/* The poll being fetched, for the case its application leaves before the answer ends.
 * One request at a time. Requires the lock. */
static struct {
    bool is_one;
    int  app;
    int  poll;
} s_abandoned;

void poller_answer_was_abandoned(const char *app_name, int request)
{
    if (s_lock == NULL || request >= HOST_REQUEST_FIRST) {
        return; /* an application's own request is not repeated by the host */
    }
    poller_task_lock();
    s_abandoned.app = id_of_locked(app_name);
    s_abandoned.poll = request;
    s_abandoned.is_one = s_abandoned.app != NO_APP;
    poller_task_unlock();
}

void poller_poll_is_due(uint32_t app, int poll)
{
    poller_task_lock();
    poll_schedule_want(&s_schedule, (int)app, poll);
    poller_task_unlock();
    poller_task_wake();
}

/* Requires the schedule lock. A connection can return before an outstanding request
 * notices that its old connection broke. */
static uint32_t s_network_generation;

void poller_network_is_down(void)
{
    poller_net_invalidate();
    poller_task_wake();
}

void poller_network_is_back(void)
{
    poller_net_invalidate();
    /* Polls missed while offline run now instead of at their next turn. */
    if (s_lock == NULL) {
        return;
    }
    poller_task_lock();
    s_network_generation++;
    poll_schedule_network_is_back(&s_schedule);
    poller_task_unlock();
    poller_task_wake();
}

/* Memory checks made by the waiting request; after MEMORY_CHECKS_MAX it fails with
 * HOST_FAILED_NO_MEMORY. */
static int s_memory_checks;

static bool has_memory_for_session(void)
{
    bool has = memory_peek(MEMORY_FOR_A_SESSION);
    if (!has) {
        /* Release idle TLS before applying the existing admission threshold. */
        poller_net_close_connection();
        has = memory_peek(MEMORY_FOR_A_SESSION);
    }
    return poll_memory_check(&s_memory_checks, has);
}

static bool session_has_memory(void)
{
    return memory_has(MEMORY_FOR_A_SESSION);
}

/* True when the wait for memory is over and pending requests get HOST_FAILED_NO_MEMORY. */
static bool has_waited_for_memory_enough(void)
{
    return poll_memory_waited_enough(&s_memory_checks, session_has_memory);
}

/* True when anything waits for the network. */
static bool wants_network(void)
{
    poller_task_lock();
    bool wanted = fetch_job_is_pending() || poll_schedule_next_wanted(&s_schedule) != NULL ||
                  poll_rounds_pending(&s_rounds);
    poller_task_unlock();
    return wanted || has_pending_request();
}

static bool s_is_holding_radio; /* touched by the task only: the radio is held */

/* While saving, the radio is held only while there is work. A network that does not
 * answer is not waited for with the radio on: the next try is a minimum poll distance
 * away. */
static void keep_radio_for_work(void)
{
    static int64_t held_since_ms, retry_at_ms;
    wifi_status_t  wifi;
    wifi_get_status(&wifi);
    /* With Wi-Fi off there is no radio to hold; holding it would make every poll wait
     * RADIO_WAIT_MS before reporting no network. */
    bool wanted = power_is_saving() && wants_network() && wifi_phase_has_radio(wifi.phase);
    if (wanted && !s_is_holding_radio) {
        /* An existing connection needs no wake-up. The retry pause limits attempts to raise
         * an offline radio only. */
        if (wifi_is_online() || uptime_ms() >= retry_at_ms) {
            power_hold_radio();
            s_is_holding_radio = true;
            held_since_ms = uptime_ms();
        } else {
            poller_task_recheck(retry_at_ms - uptime_ms());
        }
    } else if (s_is_holding_radio && !wanted) {
        poller_net_close_connection();
        power_release_radio();
        s_is_holding_radio = false;
    }
    if (s_is_holding_radio && !wifi_is_online()) {
        int64_t waited_ms = uptime_ms() - held_since_ms;
        if (waited_ms > RADIO_WAIT_MS) {
            ESP_LOGW(TAG, "no network in %d s: the radio is given back", RADIO_WAIT_MS / 1000);
            poller_net_close_connection();
            power_release_radio();
            s_is_holding_radio = false;
            retry_at_ms = uptime_ms() + (int64_t)POWER_SAVING_POLL_MIN_S * MS_PER_SECOND;
        } else {
            poller_task_recheck(RADIO_WAIT_MS - waited_ms + 1);
        }
    }
}

/* Runs the poll that has waited longest if one is due and possible, or the next item of
 * the round under way. */
static bool run_wanted_poll(void)
{
    /* Another task may move the entry once the lock is released and the application list
     * is reread during the request, so what is needed is copied now. */
    char        name[APP_NAME_MAX + 1] = "";
    poll_turn_t turn = { 0 };
    poller_task_lock();
    const poll_entry_t *wanted = poll_schedule_next_wanted(&s_schedule);
    bool                has_turn = poll_rounds_next(&s_rounds, wanted, &turn);
    int                 app = turn.app;
    int                 poll = turn.poll;
    int                 item = turn.item;
    bool                is_round = turn.is_continuation;
    bool                is_installed = has_turn && name_of(app, name);
    uint32_t            network_generation = s_network_generation;
    int64_t             cooldown_ms = is_installed ? cooldown_left_ms((uint32_t)app) : 0;
    bool deferred = cooldown_ms > 0 && deadlines_set_in(DEADLINE_POLL, (uint32_t)app, poll, cooldown_ms);
    if (deferred) {
        poll_schedule_answered(&s_schedule, app, poll);
        poll_schedule_due_soon(&s_schedule, app, poll);
        poll_rounds_answered(&s_rounds, &turn, 0);
    }
    if (turn.throttled && cooldown_ms == 0) {
        /* A sibling response stopped this round. An already requested refresh or deadline
         * stays; otherwise the next periodic round is scheduled. */
        poll_rounds_answered(&s_rounds, &turn, 0);
        uint32_t pace_ms = poll_schedule_pace_ms(&s_schedule, app, poll);
        if (pace_ms > 0 && !poll_schedule_is_due_soon(&s_schedule, app, poll)) {
            deadlines_set_in(DEADLINE_POLL, (uint32_t)app, poll, pace_ms);
        }
        poller_task_unlock();
        return true;
    }
    poller_task_unlock();
    if (!has_turn) {
        return false;
    }
    if (cooldown_ms > 0) {
        if (!deferred) {
            poller_task_recheck(cooldown_ms);
        }
        return deferred;
    }
    if (is_round && !is_installed) {
        poll_rounds_answered(&s_rounds, &turn, 0); /* removed meanwhile, with its round */
        return true;
    }
    bool has_network = wifi_is_online();
    int  why_not = has_network ? 0 : HOST_FAILED_NO_NETWORK;
    if (has_network && !has_memory_for_session()) {
        if (!has_waited_for_memory_enough()) {
            poller_task_recheck(MEMORY_CHECK_AGAIN_MS);
            return false;
        }
        why_not = HOST_FAILED_NO_MEMORY;
    }
    if (!has_network && s_is_holding_radio) {
        /* The radio is coming up: woken when it is, rechecked if it never is. */
        poller_task_recheck(RADIO_WAIT_MS);
        return false;
    }
    int items = 0;
    int method = -1; /* no request prepared */
    if (!is_round) {
        /* Taken before the answer: a poll_run() of this poll made from the answer asks for
         * the next one, and this poll's end must not undo it. */
        poller_task_lock();
        poll_schedule_answered(&s_schedule, app, poll);
        deadlines_cancel(DEADLINE_POLL, (uint32_t)app, poll);
        poller_task_unlock();
    }
    bool network_failed = why_not == HOST_FAILED_NO_NETWORK;
    bool is_refresh = false, lacks_settings = false;
    if (is_installed) {
        poller_task_lock();
        begin_answer_locked((uint32_t)app, true);
        const known_app_t *known = known_locked((uint32_t)app);
        is_refresh = known != NULL && (known->refresh_polls & (1u << poll)) != 0;
        bool has_required = known != NULL && known->has_required_settings;
        bool is_manual = known != NULL && (known->manual_polls & (1u << poll)) != 0;
        poller_task_unlock();
        /* An application that is not set up has nothing to ask with: its automatic polls wait
         * for the settings, whose saving asks them at once. */
        lacks_settings = has_required && !is_manual && poller_net_lacks_settings(name);
        if (lacks_settings) {
            network_failed = false;
        } else if (why_not != 0) {
            poller_net_poll_not_made(name, poll, why_not);
        } else if (is_refresh) {
            poller_net_refresh_is_due(name, poll);
        } else {
            items = poller_net_poll(name, poll, item, &method, &network_failed);
        }
    }
    /* A failed connection or throttled response ends the list round. A later poll starts
     * with the first item of the current list. */
    poller_task_lock();
    cooldown_ms = cooldown_left_ms((uint32_t)app);
    if (network_failed || (is_installed && s_answer_throttled)) {
        items = 0;
    }
    /* More items: the round continues between other work. */
    if (!poll_rounds_answered(&s_rounds, &turn, items)) {
        poller_task_unlock();
        return true;
    }
    /* By id: a poll of an application removed meanwhile is dropped. */
    if (network_failed) {
        poll_schedule_network_failed(&s_schedule, app, poll);
        if (network_generation != s_network_generation && wifi_is_online()) {
            poll_schedule_network_is_back(&s_schedule);
        }
    }
    int64_t pace_ms = poll_schedule_pace_ms(&s_schedule, app, poll);
    /* A poll_run() made from the answer and deferred already has its deadline. */
    bool is_due_soon = poll_schedule_is_due_soon(&s_schedule, app, poll);
    if (s_abandoned.is_one && s_abandoned.app == app && s_abandoned.poll == poll) {
        /* The answer was cut short by a user at the device: repeated when they are likely done.
         * Other methods keep their pace: an early repeat could repeat the effect on the
         * server. */
        s_abandoned.is_one = false;
        if ((method == HOST_HTTP_GET || method == HOST_HTTP_HEAD) && pace_ms > ABANDONED_AGAIN_MS) {
            pace_ms = ABANDONED_AGAIN_MS;
        }
    }
    /* Under the lock: a poll_run() deferred meanwhile must not be overwritten. */
    if (pace_ms > 0 && !is_due_soon) {
        deadlines_set_in(DEADLINE_POLL, (uint32_t)app, poll, pace_ms > cooldown_ms ? pace_ms : cooldown_ms);
    }
    if (is_installed && !lacks_settings) {
        settle_outcome_locked((uint32_t)app, s_outcome.status,
                              !is_refresh && !s_outcome.is_told && s_outcome.is_lost, false);
    }
    poller_task_unlock();
    return true;
}

static void poller_task(void *arg)
{
    (void)arg;
    power_work_begin();
    for (;;) {
        s_recheck_in_ms = NEVER;
        poller_net_connection_left_ms();
        keep_radio_for_work();
        /* A caller waits for the fetch job: it runs before the polls. */
        if (run_fetch_job()) {
            continue;
        }
        bool has_network = wifi_is_online();
        /* Polls and requests alternate so neither starves the other. */
        static bool was_request;
        if (was_request && has_network && run_wanted_poll()) {
            was_request = false;
            continue;
        }
        if (has_network && has_pending_request()) {
            if (has_memory_for_session()) {
                run_pending_request(0);
                was_request = true;
                continue;
            }
            if (has_waited_for_memory_enough()) {
                run_pending_request(HOST_FAILED_NO_MEMORY);
                continue;
            }
            poller_task_recheck(MEMORY_CHECK_AGAIN_MS);
        }
        if (fail_request_without_network()) {
            continue;
        }
        if (run_wanted_poll()) {
            was_request = false;
            continue;
        }
        poller_task_rest();
    }
}

/* Takes the installed applications as the launcher has them. State of applications still
 * installed stays, state of removed ones is dropped, polls of new ones are scheduled.
 * Returns the number of polls. Main event loop, with the lock held or before the task
 * starts. */
static int schedule_installed(void)
{
    int                   count;
    const app_manifest_t *installed = launcher_installed(&count);
    const char           *firmware = esp_app_get_description()->version;
    s_known_count = 0;
    for (int i = 0; i < count && s_known_count < LAUNCHER_INSTALLED_MAX; i++) {
        if (!app_manifest_runs_on(&installed[i], firmware)) {
            continue;
        }
        known_app_t *known = &s_known[s_known_count++];
        strcpy(known->name, installed[i].name);
        known->id = installed[i].id;
        known->poll_count = installed[i].poll_count;
        memcpy(known->poll_every_s, installed[i].poll_every_s, sizeof known->poll_every_s);
        known->manual_polls = installed[i].manual_polls;
        known->refresh_polls = installed[i].refresh_polls;
        known->has_required_settings = installed[i].has_required_settings;
        known->failures = 0;
        known->recovery_ms = 0;
        memcpy(known->poll_every_key, installed[i].poll_every_key, sizeof known->poll_every_key);
    }

    int      apps[LAUNCHER_INSTALLED_MAX];
    uint32_t owners[LAUNCHER_INSTALLED_MAX];
    for (int i = 0; i < s_known_count; i++) {
        apps[i] = (int)s_known[i].id;
        owners[i] = s_known[i].id;
    }
    poll_cooldown_keep_only(s_cooldowns, owners, s_known_count);
    poll_schedule_keep_only(&s_schedule, apps, s_known_count);
    deadlines_keep_only(DEADLINE_POLL, owners, s_known_count);
    request_queue_keep_apps(&s_queue, apps, s_known_count);
    /* Minimum distance between polls on battery. */
    poll_schedule_set_floor(&s_schedule, power_is_saving() ? POWER_SAVING_POLL_MIN_S : 0);
    for (int i = 0; i < s_known_count; i++) {
        for (int poll = 0; poll < s_known[i].poll_count; poll++) {
            uint32_t first_in_ms;
            if (poll_schedule_has(&s_schedule, apps[i], poll) ||
                !poll_schedule_add(&s_schedule, apps[i], poll, s_known[i].poll_every_s[poll],
                                   (s_known[i].manual_polls & (1u << poll)) != 0, &first_in_ms)) {
                continue;
            }
            if ((s_known[i].manual_polls & (1u << poll)) != 0) {
                continue;
            }
            /* Restores the pace the application set before the restart. The first fetch is
             * immediate regardless. */
            uint32_t kept_s = app_kv_poll_pace(s_known[i].name, poll);
            if (kept_s == 0) {
                kept_s = user_interval_seconds(&s_known[i], poll);
            }
            if (kept_s != 0) {
                bool is_another = false;
                if (!poll_schedule_set_interval(&s_schedule, apps[i], poll, kept_s, &is_another)) {
                    ESP_LOGW(TAG, "%s/%d: cannot restore poll interval", s_known[i].name, poll);
                }
            }
            if (!deadlines_has(DEADLINE_POLL, owners[i], poll)) {
                deadlines_set_in(DEADLINE_POLL, owners[i], poll, first_in_ms);
            }
        }
    }
    return s_schedule.count;
}

void poller_reschedule(void)
{
    if (s_lock == NULL) {
        return;
    }
    /* Only the minimum distance between polls changes. */
    poller_task_lock();
    poll_schedule_set_floor(&s_schedule, power_is_saving() ? POWER_SAVING_POLL_MIN_S : 0);
    poller_task_unlock();
    poller_task_wake(); /* the radio may now need to be held or released */
}

void poller_hold(void)
{
    poller_task_lock();
}

void poller_reload(void)
{
    poller_task_lock();
    poller_net_invalidate();
    int polls = schedule_installed();
    poller_task_unlock();
    poller_task_wake();
    ESP_LOGI(TAG, "applications changed: %d polls of %d applications", polls, s_known_count);
}

/* Reschedules polls only when the saving state changes, not for other settings such as
 * the time zone. */
static void follow_settings(const appconf_t *before, const appconf_t *now)
{
    if (before->power_saving != now->power_saving) {
        poller_reschedule();
    }
}

void poller_start(void)
{
    settings_watch(follow_settings);
    poller_net_start(&NET_HOST);
    poll_schedule_init(&s_schedule);
    request_queue_init(&s_queue);
    int  polls = schedule_installed();
    bool fetch_ready = fetch_job_init();
    s_lock = xSemaphoreCreateMutex();
    configASSERT(s_lock != NULL && fetch_ready);
    /* Started even with nothing to fetch: an application may request later. */
    BaseType_t ok = xTaskCreate(poller_task, "poller", TASK_STACK_BYTES, NULL, TASK_PRIORITY, &s_task);
    configASSERT(ok == pdPASS);
    ESP_LOGI(TAG, "%d polls of the installed applications are scheduled", polls);
}

/* Pace in seconds of a poll whose interval the manifest leaves to a setting; 0 when the
 * poll has no such setting or none is chosen. */
static uint32_t user_interval_seconds(const known_app_t *known, int poll)
{
    if (known->poll_every_key[poll][0] == '\0') {
        return 0;
    }
    char    chosen[APP_SETTING_VALUE_MAX + 1];
    int32_t length = app_kv_get(known->name, known->poll_every_key[poll], chosen, (int32_t)sizeof chosen - 1);
    if (length <= 0) {
        return 0;
    }
    chosen[length] = '\0';
    return poll_schedule_normalize_interval(app_manifest_interval_seconds(chosen));
}

/* The application's settings changed: its polls are fetched at once and those whose pace
 * is a setting take the new pace. */
void poller_hurry(const char *app_name)
{
    poller_net_invalidate();
    poller_task_wake();
    int app = app_id_of(app_name);
    if (app == NO_APP) {
        return;
    }
    /* The application's record is copied under the lock that its rebuild holds; the store reads
     * below run without it. */
    known_app_t known = { 0 };
    bool        is_known = false;
    poller_task_lock();
    /* A manifest poll's templates were expanded with the previous settings. Explicit HTTP
     * requests still receive their terminal callback; their application owns the context. */
    if (s_answering_app == (uint32_t)app && s_answering_poll) {
        s_answer_invalidated = true;
    }
    for (int i = 0; i < s_known_count && !is_known; i++) {
        if ((int)s_known[i].id == app) {
            s_known[i].failures = 0; /* another configuration: its failures are not this one's */
            s_known[i].recovery_ms = 0;
            known = s_known[i];
            is_known = true;
        }
    }
    poller_task_unlock();
    for (int poll = 0; is_known && poll < known.poll_count; poll++) {
        if ((known.manual_polls & (1u << poll)) != 0 || known.poll_every_key[poll][0] == '\0' ||
            app_kv_poll_pace(app_name, poll) != 0) {
            continue;
        }
        uint32_t pace_s = user_interval_seconds(&known, poll);
        bool     is_another = false;
        poller_task_lock();
        bool updated = poll_schedule_set_interval(
            &s_schedule, app, poll, pace_s != 0 ? pace_s : known.poll_every_s[poll], &is_another);
        poller_task_unlock();
        if (!updated) {
            ESP_LOGW(TAG, "%s/%d: cannot apply poll setting", app_name, poll);
        } else if (is_another) {
            ESP_LOGI(TAG, "%s/%d: every %u s by its setting", app_name, poll,
                     (unsigned)(pace_s != 0 ? pace_s : known.poll_every_s[poll]));
        }
    }
    poller_task_lock();
    poll_schedule_want_of(&s_schedule, app);
    poller_task_unlock();
    poller_task_wake();
}

/* poll_run() at most once a second (host_api.h): one asked sooner is made when the second is
 * up, so an application that asks again from every answer does not keep the network to itself. */
#define POLL_NOW_EVERY_MS 1000
static int64_t s_polled_now_at_ms = -POLL_NOW_EVERY_MS;

bool poller_poll_now(const char *app_name, int poll)
{
    int app = app_id_of(app_name);
    if (app == NO_APP) {
        return false;
    }
    poller_task_lock();
    if (!poll_schedule_has(&s_schedule, app, poll)) {
        poller_task_unlock();
        return false;
    }
    if (poll_schedule_is_wanted(&s_schedule, app, poll)) {
        poller_task_unlock();
        return true;
    }
    int64_t now_ms = uptime_ms();
    int64_t since_ms = now_ms - s_polled_now_at_ms;
    if (since_ms < POLL_NOW_EVERY_MS) {
        if (deadlines_set_in(DEADLINE_POLL, (uint32_t)app, poll, POLL_NOW_EVERY_MS - since_ms)) {
            poll_schedule_due_soon(&s_schedule, app, poll);
        }
        poller_task_unlock();
        return true;
    }
    s_polled_now_at_ms = now_ms;
    poll_schedule_want(&s_schedule, app, poll);
    poller_task_unlock();
    poller_task_wake();
    return true;
}

int32_t poller_set_interval(const char *app_name, int poll, uint32_t every_s)
{
    int app = app_id_of(app_name);
    if (app == NO_APP || poll < 0 ||
        (every_s != 0 && (every_s < APP_POLL_EVERY_MIN_S || every_s > APP_POLL_EVERY_MAX_S))) {
        return HOST_ERR_ARGUMENT;
    }
    poller_task_lock();
    const poll_entry_t *entry = NULL;
    for (int i = 0; i < s_schedule.count; i++) {
        if (s_schedule.entries[i].app == app && s_schedule.entries[i].poll == poll) {
            entry = &s_schedule.entries[i];
            break;
        }
    }
    bool found = entry != NULL && !entry->manual;
    poller_task_unlock();
    if (!found) {
        return HOST_ERR_ARGUMENT;
    }
    uint32_t effective_s = every_s;
    if (effective_s == 0) {
        for (int i = 0; i < s_known_count; i++) {
            if ((int)s_known[i].id == app) {
                effective_s = user_interval_seconds(&s_known[i], poll);
                if (effective_s == 0) {
                    effective_s = s_known[i].poll_every_s[poll];
                }
                break;
            }
        }
    }
    if (!app_kv_set_poll_pace(app_name, poll, every_s)) {
        return HOST_ERR_FAILED;
    }
    bool is_another = false;
    poller_task_lock();
    bool     updated = poll_schedule_set_interval(&s_schedule, app, poll, effective_s, &is_another);
    uint32_t pace_ms = poll_schedule_pace_ms(&s_schedule, app, poll);
    if (updated && is_another && deadlines_set_in(DEADLINE_POLL, (uint32_t)app, poll, pace_ms)) {
        /* The cooldown also covers later items of this round. Neither completion nor a
         * reconnect may bring the deadline forward. */
        poll_schedule_due_soon(&s_schedule, app, poll);
    }
    poller_task_unlock();
    return updated ? HOST_OK : HOST_ERR_ARGUMENT;
}
