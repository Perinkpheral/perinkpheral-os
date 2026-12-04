/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app_delivery.h"
#include "app_manifest.h"

#ifdef __cplusplus
extern "C" {
#endif

/* HTTP requests of the poller: one at a time on the calling task, each to its end.
 * The answer is delivered while the call runs. */

typedef struct {
    /* Delivers an answer, or a failure when there is none. The data is valid only until
     * this returns. Returns whether an instance accepts the rest of a piecewise answer;
     * when none does, the answer is not read further. */
    bool (*deliver)(const char *app_name, const app_delivery_t *delivery);
    /* The final response specified a delay. Called once, before reading the body. */
    void (*retry_after)(int seconds);
    /* Whether the terminal answer reached its receiving instance. */
    bool (*answer_was_delivered)(void);
} poller_net_host_t;

/* Connection lifecycle: invalidate from any task, check/close on the poller task. */
void    poller_net_invalidate(void);
void    poller_net_close_connection(void);
int64_t poller_net_connection_left_ms(void);

void poller_net_start(const poller_net_host_t *host);

/* Value of a setting of the application named by `context`: what {{key}} expands to in
 * its addresses and headers. */
bool poller_net_setting_of(void *context, const char *key, char *value, size_t value_size);

/* Makes poll `poll_number` of the application's manifest; for a poll with "each", the
 * request for item `item` of the list. Returns the number of items of the list, 0 for
 * a poll of one request or an empty list. Normal expansion decides whether the
 * empty-list request is ready. Writes the method being sent to `method` before
 * delivering any answer; leaves it unchanged when no request is prepared.
 * `network_failed` separates transport failures from HTTP refusals, invalid bodies
 * and local failures. */
int poller_net_poll(const char *app_name, int poll_number, int item, int *method, bool *network_failed);

/* A refresh poll (one without a "url") is due: the application is told with an empty whole
 * answer of status 0 under the poll's number, and makes its own requests. */
void poller_net_refresh_is_due(const char *app_name, int poll_number);
/* Whether a setting with "required": true of the application has no value. */
bool poller_net_lacks_settings(const char *app_name);
/* Reports a poll that cannot be made; `why` is a HOST_FAILED_* (no network, no memory).
 * Only the application on the screen receives it. */
void poller_net_poll_not_made(const char *app_name, int poll_number, int why);

/* A request of the application's own, answered under `number`. */
typedef struct {
    int                 number;
    int                 method; /* a HOST_HTTP_*, or APP_REQUEST_TCP */
    const char         *url;
    const app_header_t *headers;
    int                 header_count;
    const uint8_t      *body;
    int                 body_length;
    /* APP_REQUEST_TCP: `url` is the address and `body` the bytes to send. */
    int quiet_ms;
    int listen_ms;
} poller_ask_t;

void poller_net_request(const char *app_name, const poller_ask_t *ask);

/* The request under `number` was not made: `why` is a HOST_FAILED_*. */
/* `is_exchange`: the request was a TCP exchange, whose failure is never a document's. */
void poller_net_report_failure(const char *app_name, int number, int why, bool is_exchange);

/* A file for the host itself: `take` receives it in pieces. Returns true when it came
 * whole. `http_status` is 0 when the server was not reached, or
 * HOST_FAILED_NO_ANSWER/HOST_FAILED_TIMEOUT when its body was interrupted.
 * Consumer refusals and size limits retain the HTTP status. */
typedef bool (*poller_net_take_fn)(void *context, const uint8_t *piece, size_t length);
bool poller_net_fetch(const char *url, size_t max_bytes, poller_net_take_fn take, void *context,
                      int *http_status);

#ifdef __cplusplus
}
#endif
