/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include "poller_request.h"
#include "esp_http_client.h"

void poller_deliver_start(const poller_net_host_t *host);
void poller_deliver_set_item(int item);
void poller_deliver_retry_after(int seconds);
bool poller_deliver_answer(const char *app_name, const app_delivery_t *delivery);
void poller_deliver_values(const char *app_name, int request, int http_status,
                           const host_answer_info_t *response, const answer_headers_t *headers,
                           json_pick_t *picked);
bool poller_deliver_piece(const char *app_name, int request, int http_status,
                          const host_answer_info_t *response, const answer_headers_t *headers,
                          const uint8_t *data, size_t length, int flags);
/* Ends an answer whose rest no instance accepts; told only to the instance receiving it. */
void poller_deliver_close_unwanted(const char *app_name, int request, const host_answer_info_t *response,
                                   const answer_headers_t *headers);
void poller_deliver_fetch_values(request_t *request, esp_http_client_handle_t client, const char *app_name,
                                 int poll_number, int http_status);
void poller_deliver_fetch_pieces(request_t *request, esp_http_client_handle_t client, const char *app_name,
                                 int poll_number, int http_status);
void poller_deliver_failure_to(const char *app_name, int poll_number, bool wants_values, int why,
                               bool only_on_screen);
void poller_deliver_failure(const char *app_name, int poll_number, bool wants_values, int why);
/* The failure of a TCP exchange: raw whatever format the manifest names, so no document is told. */
void poller_deliver_exchange_failure(const char *app_name, int request, int why);

/* Checks terminal delivery before retaining the connection. */
bool poller_deliver_was_received(void);
