/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include "poller_request.h"
#include "esp_http_client.h"

#define HTTP_OK_FIRST 200
#define HTTP_OK_LAST  299
#define READ_TOO_LONG (-1000) /* poller_session_read_piece(): past the answer's time */

void poller_session_start(void);
/* Invalidated from any task; all client access and cleanup stay on the poller task. */
void poller_session_invalidate(void);
void poller_session_close_connection(void);
/* Closes expired, invalidated or offline connections; -1 when none remains. */
int64_t poller_session_connection_left_ms(void);
void    poller_session_perform(request_t *request, const char *app_name, int number, int method,
                               const uint8_t *body, int body_length, bool only_listed_hosts);

/* Makes the TCP exchange of raw_tcp_send(): request->poll.url is its address, already expanded.
 * The destination is authorized again against the current settings. A kept HTTP connection is
 * closed first; the exchange's own is never kept. */
void poller_session_exchange(request_t *request, const char *app_name, int number, const uint8_t *data,
                             int data_length, int quiet_ms, int listen_ms);

/* Delivery uses the session's watchdog and unwatches before closing a failed answer. */
int64_t poller_session_now_ms(void);
void    poller_session_abort_at(int64_t by_ms);
void    poller_session_unwatch(void);
int     poller_session_read_piece(esp_http_client_handle_t client, uint8_t *piece);

/* Catalog and install downloads share the watchdog and HTTP channel. */
bool poller_session_fetch(const char *url, size_t max_bytes, poller_net_take_fn take, void *context,
                          int *http_status);
