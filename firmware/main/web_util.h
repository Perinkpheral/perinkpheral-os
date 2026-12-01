/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_http_server.h"

#include "json_tree.h"
#include "memory.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Shared request and response helpers of web_server.c, web_device.c, web_ota.c,
 * web_apps.c, web_screen.c, devtools.c. */

/* A route: an address and the checks run before its handler. The checks belong to the
 * table, so a handler cannot omit them. Each part keeps its own table;
 * web_server_start() registers them all. */
typedef enum {
    WEB_OWN_PAGE, /* refused to another site's page, for reads as well as changes */
    WEB_OPEN,     /* open to anybody: the page itself */
} web_scope_t;

#define WEB_NO_MEMORY_NEED MEMORY_NEEDS

/* Handler duration. The server has one task: a handler that waits for a person at the
 * device (up to a minute) or a download runs on its own task, or the page hears nothing
 * meanwhile. */
typedef enum {
    WEB_AT_ONCE, /* on the server's task */
    WEB_WAITS,   /* on a task of its own, one such request at a time */
} web_pace_t;

typedef struct {
    const char    *uri;
    httpd_method_t method;
    esp_err_t (*handler)(httpd_req_t *request);
    memory_need_t memory; /* refused with "Not enough memory." without it; WEB_NO_MEMORY_NEED */
    web_scope_t   scope;
    web_pace_t    pace;
} web_route_t;

#define WEB_ROUTE_COUNT(table) (sizeof(table) / sizeof((table)[0]))

#define WEB_STATUS_BAD_REQUEST "400 Bad Request"
#define WEB_STATUS_FORBIDDEN   "403 Forbidden"
#define WEB_STATUS_STORAGE     "500 Internal Server Error"
#define WEB_STATUS_BUSY        "503 Service Unavailable"

/* JSON, freed after it is sent. */
esp_err_t web_send_json(httpd_req_t *request, const char *http_status, json_t *json);
/* {"<field>": "<message>"}: "ok" with the result, "error" with the reason. */
esp_err_t web_send_message(httpd_req_t *request, const char *http_status, const char *field,
                           const char *message);
esp_err_t web_send_text(httpd_req_t *request, const char *http_status, const char *text);
/* {"error": message} with the status; web_send_error with 400. */
static inline esp_err_t web_send_failure(httpd_req_t *request, const char *http_status, const char *message)
{
    return web_send_message(request, http_status, "error", message);
}
static inline esp_err_t web_send_error(httpd_req_t *request, const char *message)
{
    return web_send_failure(request, WEB_STATUS_BAD_REQUEST, message);
}
/* {"ok": message} with 200. */
static inline esp_err_t web_send_ok(httpd_req_t *request, const char *message)
{
    return web_send_message(request, "200 OK", "ok", message);
}

/* Reads the next bytes of the request body; 0 or less when the client is gone or has
 * stopped sending. Bounded wait: a silent client would hold the server and, in an
 * upload, the firmware slot. */
int web_receive(httpd_req_t *request, char *buffer, size_t length);

/* Reads the whole body as a terminated string into `body` of `body_size`; false when
 * it is missing, too long or the client went away. */
bool web_read_body(httpd_req_t *request, char *body, size_t body_size);
/* The same, allocated: at most `max_bytes`; NULL when absent. The caller frees it. */
char *web_read_body_alloc(httpd_req_t *request, size_t max_bytes);

/* Reads a query string value; false when the key is absent or the value does not fit. */
bool web_query_value(httpd_req_t *request, const char *key, char *value, size_t value_size);

#ifdef __cplusplus
}
#endif
