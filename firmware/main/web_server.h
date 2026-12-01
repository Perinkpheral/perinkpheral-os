/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>

#include "esp_http_server.h"

#include "memory.h"
#include "web_util.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The device's web page and its API. Route tables: the page and the common request
 * checks in web_server.c, the device and its settings in web_device.c, firmware in
 * web_ota.c, applications, catalogs and glyph packs in web_apps.c, the frame in
 * web_screen.c, development tools in devtools.c; docs/specification.md (Web UI)
 * describes each.
 *
 * The server changes nothing itself: a handler asks the main event loop (events_call())
 * and answers with the result. */
void web_server_start(void);

bool web_server_is_up(void);

/* Capacity of a message sent to the page, e.g. "Invalid value: <key>.". */
#define WEB_MESSAGE_MAX 64

/* Refuses a firmware upload with 409: the main image is written by recovery (web_ota.c). */
esp_err_t web_server_refuse_firmware(httpd_req_t *request);

/* Irreversible actions run only after a confirmation on the device. Returns false, with
 * the response already sent, when the question is not confirmed or another one is open. */
bool web_server_is_confirmed_on_device(httpd_req_t *request, const char *first, const char *second, int icon,
                                       const char *action);

/* True when there is memory for a response of this kind; otherwise the response is
 * "Not enough memory." and false is returned. */
bool web_server_has_memory(httpd_req_t *request, memory_need_t need);

#ifdef __cplusplus
}
#endif
