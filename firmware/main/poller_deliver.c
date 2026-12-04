/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "poller_deliver.h"
#include "poller_session.h"

#include <stdlib.h>
#include "esp_log.h"
#include "host_api.h"
#include "units.h"

static const char              *DELIVER_TAG = "poller";
static const poller_net_host_t *s_host;

void poller_deliver_start(const poller_net_host_t *host)
{
    s_host = host;
}

bool poller_deliver_was_received(void)
{
    return s_host->answer_was_delivered == NULL || s_host->answer_was_delivered();
}

void poller_deliver_retry_after(int seconds)
{
    s_host->retry_after(seconds);
}

#define ANSWER_MAX_BYTES HOST_ANSWER_MAX
/* Deadlines for one answer: a slow server must not hold the only connection.
 * Picked values allow 256 KB, pieces 4 MB. The session watchdog enforces them inside
 * a read too. */
#define VALUES_WITHIN_MS (60 * MS_PER_SECOND)
#define PIECES_WITHIN_MS (5 * MS_PER_MINUTE)

bool poller_deliver_answer(const char *app_name, const app_delivery_t *delivery)
{
    return s_host->deliver(app_name, delivery);
}

/* Item of the list a poll with "each" iterates; -1 for any other poll. */
static int s_item = -1;

void poller_deliver_values(const char *app_name, int request, int http_status,
                           const host_answer_info_t *response, const answer_headers_t *headers,
                           json_pick_t *picked)
{
    app_delivery_t delivery = { .kind = APP_DELIVERY_VALUES,
                                .request = request,
                                .http_status = http_status,
                                .response = response,
                                .headers = headers,
                                .picked = picked,
                                .has_item = s_item >= 0,
                                .item = s_item };
    poller_deliver_answer(app_name, &delivery);
}

bool poller_deliver_piece(const char *app_name, int request, int http_status,
                          const host_answer_info_t *response, const answer_headers_t *headers,
                          const uint8_t *data, size_t length, int flags)
{
    app_delivery_t delivery = { .kind = APP_DELIVERY_PIECE,
                                .request = request,
                                .http_status = http_status,
                                .response = response,
                                .headers = headers,
                                .data = data,
                                .length = length,
                                .flags = flags,
                                .has_item = s_item >= 0,
                                .item = s_item };
    return poller_deliver_answer(app_name, &delivery);
}

/* Closes an answer whose rest no instance accepts. Delivered only to the instance receiving
 * that answer, never to a new instance as a failure of its own. */
static void close_unwanted_answer(const char *app_name, int request, const host_answer_info_t *response,
                                  const answer_headers_t *headers)
{
    app_delivery_t delivery = { .kind = APP_DELIVERY_PIECE,
                                .request = request,
                                .http_status = HOST_FAILED_NO_ANSWER,
                                .response = response,
                                .headers = headers,
                                .flags = HOST_DATA_FAILED,
                                .is_closing = true,
                                .has_item = s_item >= 0,
                                .item = s_item };
    poller_deliver_answer(app_name, &delivery);
}

void poller_deliver_close_unwanted(const char *app_name, int request, const host_answer_info_t *response,
                                   const answer_headers_t *headers)
{
    close_unwanted_answer(app_name, request, response, headers);
}

void poller_deliver_set_item(int item)
{
    s_item = item;
}

/* Reads picked values to the end. Failed answers release TLS before background delivery. */
void poller_deliver_fetch_values(request_t *request, esp_http_client_handle_t client, const char *app_name,
                                 int poll_number, int http_status)
{
    int path_count = request->poll.pick_count;
    for (int i = 0; i < path_count; i++) {
        request->paths[i] = request->poll.pick[i];
    }
    json_pick_init(&request->pick, request->paths, path_count);
    bool wants_lists = false;
    for (int i = 0; i < path_count; i++) {
        wants_lists = wants_lists || json_pick_is_list(&request->pick, i);
    }
    char *list = wants_lists ? malloc(HOST_LIST_BYTES) : NULL;
    if (wants_lists && list == NULL) {
        /* Without the list buffer every list would be empty and pass for a valid answer. */
        poller_session_unwatch();
        esp_http_client_close(client);
        poller_deliver_values(app_name, poll_number, HOST_FAILED_NO_MEMORY, &request->response,
                              &request->headers, &request->pick);
        return;
    }
    json_pick_lists(&request->pick, list, HOST_LIST_BYTES);
    size_t total = 0;
    int    length;
    bool   is_whole = true;
    poller_session_abort_at(poller_session_now_ms() + VALUES_WITHIN_MS);
    while ((length = poller_session_read_piece(client, request->piece)) > 0) {
        total += (size_t)length;
        if (total > ANSWER_MAX_BYTES ||
            !json_pick_feed(&request->pick, (char *)request->piece, (size_t)length)) {
            is_whole = false;
            break;
        }
    }
    if (!json_pick_finish(&request->pick)) {
        is_whole = false; /* "{\"price\":123": values, and no document around them */
    }
    if (length == 0 && !esp_http_client_is_complete_data_received(client)) {
        length = -1;
    }
    request->network_failed = length < 0 && http_status >= HTTP_OK_FIRST && http_status <= HTTP_OK_LAST;
    request->answer_complete = length == 0 && is_whole;
    poller_session_unwatch();
    if (!request->answer_complete || !esp_http_client_is_persistent_connection(client)) {
        esp_http_client_close(client);
    }
    bool is_ok = http_status >= HTTP_OK_FIRST && http_status <= HTTP_OK_LAST;
    if ((length < 0 || !is_whole) && !is_ok) {
        /* A refusal (401 with a login page, 404, 503) is delivered as is: its status is the
         * answer, and a body that is not whole JSON gives no values. */
        json_pick_init(&request->pick, request->paths, path_count);
    } else if (length < 0 || !is_whole) {
        /* Interrupted, too long or not JSON: a partial read is not an answer. */
        http_status = total > ANSWER_MAX_BYTES  ? HOST_FAILED_TOO_LARGE
                      : length == READ_TOO_LONG ? HOST_FAILED_TIMEOUT
                                                : HOST_FAILED_NO_ANSWER;
        if (length == READ_TOO_LONG) {
            ESP_LOGW(DELIVER_TAG, "%s/%d: the answer took over %d s", app_name, poll_number,
                     VALUES_WITHIN_MS / MS_PER_SECOND);
        }
    }
    if (json_pick_is_cut(&request->pick)) {
        ESP_LOGW(DELIVER_TAG, "%s/%d: list elements beyond %d bytes were dropped", app_name, poll_number,
                 HOST_LIST_BYTES);
    }
    poller_deliver_values(app_name, poll_number, http_status, &request->response, &request->headers,
                          &request->pick);
    free(list);
}

/* Delivers the answer in pieces. A piece is delivered once the next one has been
 * read, so the last one can be flagged as last. */
void poller_deliver_fetch_pieces(request_t *request, esp_http_client_handle_t client, const char *app_name,
                                 int poll_number, int http_status)
{
    if (http_status < HTTP_OK_FIRST || http_status > HTTP_OK_LAST) {
        app_delivery_t headers = { .kind = APP_DELIVERY_PIECE,
                                   .request = poll_number,
                                   .http_status = http_status,
                                   .response = &request->response,
                                   .headers = &request->headers,
                                   .flags = HOST_DATA_FIRST,
                                   .headers_only = true,
                                   .has_item = s_item >= 0,
                                   .item = s_item };
        if (!poller_deliver_answer(app_name, &headers)) {
            close_unwanted_answer(app_name, poll_number, &request->response, &request->headers);
            return;
        }
    }
    uint8_t *piece = request->piece, *next = request->next_piece;
    poller_session_abort_at(poller_session_now_ms() + PIECES_WITHIN_MS);
    int    length = poller_session_read_piece(client, piece);
    int    next_length = 0;
    int    flags = HOST_DATA_FIRST;
    size_t total = 0;
    while (length >= 0) {
        total += (size_t)length;
        next_length = length == HOST_DATA_CHUNK_MAX ? poller_session_read_piece(client, next) : 0;
        if (next_length < 0 || total > HOST_ANSWER_PIECES_MAX) {
            break;
        }
        if (next_length == 0) {
            if (!esp_http_client_is_complete_data_received(client)) {
                next_length = -1;
                break;
            }
            flags |= HOST_DATA_LAST;
        }
        bool is_rest_wanted = poller_deliver_piece(app_name, poll_number, http_status, &request->response,
                                                   &request->headers, piece, (size_t)length, flags);
        if (flags & HOST_DATA_LAST) {
            request->answer_complete = true;
            return;
        }
        if (!is_rest_wanted) {
            /* No instance accepts the rest: the instance is gone, or its result is already
             * decided. Stopping early frees the only connection for the polls of every
             * application. */
            ESP_LOGI(DELIVER_TAG, "%s/%d: the rest of the answer is not wanted", app_name, poll_number);
            close_unwanted_answer(app_name, poll_number, &request->response, &request->headers);
            return;
        }
        flags = 0;
        uint8_t *swapped = piece;
        piece = next;
        next = swapped;
        length = next_length;
    }
    bool is_too_long = length == READ_TOO_LONG || next_length == READ_TOO_LONG;
    request->network_failed = (length < 0 || next_length < 0) && total <= HOST_ANSWER_PIECES_MAX &&
                              http_status >= HTTP_OK_FIRST && http_status <= HTTP_OK_LAST;
    if (is_too_long) {
        ESP_LOGW(DELIVER_TAG, "%s/%d: the answer took over %d s", app_name, poll_number,
                 PIECES_WITHIN_MS / MS_PER_SECOND);
    }
    poller_deliver_piece(app_name, poll_number,
                         total > HOST_ANSWER_PIECES_MAX ? HOST_FAILED_TOO_LARGE
                         : is_too_long                  ? HOST_FAILED_TIMEOUT
                                                        : HOST_FAILED_NO_ANSWER,
                         &request->response, &request->headers, NULL, 0, HOST_DATA_FAILED);
}

/* `why` is a HOST_FAILED_* in place of the HTTP status.
 * `only_on_screen`: do not load a sleeping application for it. */
void poller_deliver_failure_to(const char *app_name, int poll_number, bool wants_values, int why,
                               bool only_on_screen)
{
    app_delivery_t delivery = { .request = poll_number,
                                .http_status = why,
                                .only_on_screen = only_on_screen,
                                .has_item = s_item >= 0,
                                .item = s_item };
    if (wants_values) {
        delivery.kind = APP_DELIVERY_VALUES;
    } else {
        delivery.kind = APP_DELIVERY_PIECE;
        delivery.flags = HOST_DATA_FAILED;
    }
    poller_deliver_answer(app_name, &delivery);
}

void poller_deliver_failure(const char *app_name, int poll_number, bool wants_values, int why)
{
    poller_deliver_failure_to(app_name, poll_number, wants_values, why, false);
}

void poller_deliver_exchange_failure(const char *app_name, int request, int why)
{
    static const answer_headers_t RAW_ONLY = { .raw_only = true };
    app_delivery_t                delivery = { .kind = APP_DELIVERY_PIECE,
                                               .request = request,
                                               .http_status = why,
                                               .headers = &RAW_ONLY,
                                               .flags = HOST_DATA_FAILED };
    poller_deliver_answer(app_name, &delivery);
}
