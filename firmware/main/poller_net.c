/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "poller_net.h"
#include "poller_request.h"
#include "poller_session.h"
#include "poller_deliver.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "app_kv.h"
#include "app_store.h"
#include "events.h"
#include "host_api.h"
#include "storage.h"

/* Request preparation and the public HTTP API. Sessions and delivery run synchronously
 * on the caller's poller task, one request at a time. */
static const char *TAG = "poller";

void poller_net_start(const poller_net_host_t *host)
{
    poller_deliver_start(host);
    poller_session_start();
}

void poller_net_invalidate(void)
{
    poller_session_invalidate();
}

void poller_net_close_connection(void)
{
    poller_session_close_connection();
}

int64_t poller_net_connection_left_ms(void)
{
    return poller_session_connection_left_ms();
}

/* Resolves {{key}} of a poll from the application's own store. */
bool poller_net_setting_of(void *context, const char *key, char *value, size_t value_size)
{
    const char *app_name = context;
    int32_t     length = app_kv_get_or_default(app_name, key, value, (int32_t)value_size - 1);
    if (length < 0) {
        return false;
    }
    value[length] = '\0';
    return true;
}

/* The main event loop is the sole writer of application KV values. */
typedef struct {
    const char *app_name;
    bool        lacks;
} settings_question_t;

static void ask_settings_in_host_loop(void *argument)
{
    settings_question_t *question = argument;
    char                *manifest = app_store_read_manifest(STORAGE_APPS_ROOT, question->app_name);
    question->lacks = manifest != NULL && (app_manifest_unset_settings(manifest, app_kv_setting_state,
                                                                       (void *)question->app_name) &
                                           APP_SETTINGS_REQUIRED_UNSET) != 0;
    free(manifest);
}

bool poller_net_lacks_settings(const char *app_name)
{
    settings_question_t question = { .app_name = app_name };
    events_call_blocking(ask_settings_in_host_loop, &question);
    return question.lacks;
}

void poller_net_refresh_is_due(const char *app_name, int poll_number)
{
    app_delivery_t delivery = { .kind = APP_DELIVERY_REFRESH, .request = poll_number };
    poller_deliver_answer(app_name, &delivery);
}

static bool load_poll(request_t *request, const char *app_name, int poll_number)
{
    errno = 0;
    char *manifest = app_store_read_manifest(STORAGE_APPS_ROOT, app_name);
    bool  parsed = manifest != NULL &&
                   app_manifest_parse_poll(manifest, poll_number, &request->poll) == APP_MANIFEST_OK;
    free(manifest);
    return parsed;
}

/* Reports a poll that cannot be made. Only the application on the screen receives
 * APP_DELIVERY_POLL_FAILED; others stay unloaded. */
void poller_net_poll_not_made(const char *app_name, int poll_number, int why)
{
    app_delivery_t delivery = {
        .kind = APP_DELIVERY_POLL_FAILED, .request = poll_number, .http_status = why, .only_on_screen = true
    };
    poller_deliver_answer(app_name, &delivery);
}

/* Writes item `item` of a list setting to `text`; returns the number of items. */
static int list_item(const char *app_name, const char *key, int item, char *text, size_t size)
{
    char list[APP_SETTING_VALUE_MAX + 1];
    text[0] = '\0';
    if (!poller_net_setting_of((void *)app_name, key, list, sizeof list) || list[0] == '\0') {
        return 0;
    }
    int count = 0;
    for (char *at = list;; count++) {
        char *end = strchr(at, '\n');
        if (end != NULL) {
            *end = '\0';
        }
        if (count == item) {
            strlcpy(text, at, size);
        }
        if (end == NULL) {
            return count + 1;
        }
        at = end + 1;
    }
}

int poller_net_poll(const char *app_name, int poll_number, int item, int *method, bool *network_failed)
{
    *network_failed = false;
    request_t *request = calloc(1, sizeof *request);
    if (request == NULL) {
        ESP_LOGW(TAG, "%s/%d: no memory for the request", app_name, poll_number);
        poller_net_poll_not_made(app_name, poll_number, HOST_FAILED_NO_MEMORY);
        return 0;
    }
    int items = 0;
    if (load_poll(request, app_name, poll_number)) {
        if (request->poll.each_key[0] != '\0') {
            items = list_item(app_name, request->poll.each_key, item, request->item, sizeof request->item);
            /* An item claimed by another poll's prefix is skipped. {{key}} expands to the item
             * without this poll's prefix. */
            const char *value;
            if (items > 0 && !app_manifest_poll_matches(&request->poll, request->item, &value)) {
                free(request);
                return items;
            }
            if (items > 0 && value != request->item) {
                memmove(request->item, value, strlen(value) + 1);
            }
        }
        /* An empty list expands its stored value normally, without an item override. */
        poller_deliver_set_item(items > 0 ? item : -1);
        if (items == 0 && request->poll.each_key[0] != '\0') {
            request->poll.each_key[0] = '\0';
        }
        *method = request->poll.method;
        poller_session_perform(request, app_name, poll_number, *method, NULL, 0, false);
        *network_failed = request->network_failed;
        poller_deliver_set_item(-1);
    } else {
        poller_net_poll_not_made(app_name, poll_number,
                                 errno == ENOMEM ? HOST_FAILED_NO_MEMORY : HOST_FAILED_NOT_READY);
    }
    free(request);
    return items;
}

void poller_net_request(const char *app_name, const poller_ask_t *ask)
{
    request_t *request = calloc(1, sizeof *request);
    if (request == NULL) {
        ESP_LOGW(TAG, "%s/%d: no memory for the request", app_name, ask->number);
        poller_net_report_failure(app_name, ask->number, HOST_FAILED_NO_MEMORY,
                                  ask->method == APP_REQUEST_TCP);
        return;
    }
    /* A request is an unscheduled poll with the same URL and headers. */
    strlcpy(request->poll.url, ask->url, sizeof request->poll.url);
    if (ask->header_count > 0) {
        memcpy(request->poll.headers, ask->headers,
               (size_t)ask->header_count * sizeof request->poll.headers[0]);
    }
    request->poll.header_count = ask->header_count;
    if (ask->method == APP_REQUEST_TCP) {
        poller_session_exchange(request, app_name, ask->number, ask->body, ask->body_length, ask->quiet_ms,
                                ask->listen_ms);
        free(request);
        return;
    }
    poller_session_perform(request, app_name, ask->number, ask->method, ask->body, ask->body_length, true);
    free(request);
}

void poller_net_report_failure(const char *app_name, int number, int why, bool is_exchange)
{
    if (is_exchange) {
        poller_deliver_exchange_failure(app_name, number, why);
        return;
    }
    poller_deliver_failure(app_name, number, false, why);
}

bool poller_net_fetch(const char *url, size_t max_bytes, poller_net_take_fn take, void *context,
                      int *http_status)
{
    return poller_session_fetch(url, max_bytes, take, context, http_status);
}
