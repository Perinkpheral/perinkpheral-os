/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app_manifest.h"
#include "host_api.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Raw requests (http_send) and TCP exchanges (raw_tcp_send) waiting for the network, which runs one at a time. Each application has
 * at most HOST_HTTP_PENDING_MAX waiting. A request is one allocation of its own size; all together
 * take at most REQUEST_QUEUE_BYTES_MAX (a request is a URL and a few headers, 100-200 bytes; a body
 * is rare). Applications take turns: the next request is the oldest of an application other than
 * the one served last. Pure, host-tested; a caller that shares it between tasks holds a lock
 * around each call. */

#define REQUEST_QUEUE_APPS      24 /* applications that may have requests waiting */
#define REQUEST_QUEUE_SLOTS     (REQUEST_QUEUE_APPS * HOST_HTTP_PENDING_MAX)
#define REQUEST_QUEUE_BYTES_MAX (16 * 1024)
#define REQUEST_QUEUE_NO_APP    0 /* no application has this id */

typedef struct {
    int      app; /* the application's id */
    char     app_name[APP_NAME_MAX + 1];
    int      number; /* what the answer is delivered under: the application's tag */
    uint32_t order;  /* the oldest goes first */
    /* Of a TCP exchange; 0 for an HTTP request. They lie where the device's build pads the
     * record before the 64-bit time, so a request takes no more of the queue than it did. */
    uint16_t quiet_ms;
    uint16_t listen_ms;
    int64_t  queued_ms;
    int      method;
    int      header_count;
    int      body_length;
    size_t   bytes; /* of the whole block */
    /* The URL, terminated; each header's name and value, terminated; the body. */
    char text[];
} queued_request_t;

typedef struct {
    queued_request_t *slots[REQUEST_QUEUE_SLOTS];
    size_t            bytes;
    uint32_t          next_order;
    int               last_served; /* the application served last */
} request_queue_t;

void request_queue_init(request_queue_t *queue);

typedef enum {
    REQUEST_QUEUE_ADDED,
    REQUEST_QUEUE_FULL, /* the application has its maximum waiting, or no space is left */
    REQUEST_QUEUE_NO_MEMORY,
} request_queue_result_t;

request_queue_result_t request_queue_add(request_queue_t *queue, int app, const char *app_name, int number,
                                         int method, const char *url, const app_header_t *headers,
                                         int header_count, const uint8_t *body, int body_length,
                                         int64_t now_ms);

/* A TCP exchange (raw_tcp_send): its method is APP_REQUEST_TCP, its address stands where the URL
 * does and its bytes where the body does. It waits and takes turns as any request. */
request_queue_result_t request_queue_add_exchange(request_queue_t *queue, int app, const char *app_name,
                                                  int number, const char *address, const uint8_t *data,
                                                  int data_length, int quiet_ms, int listen_ms,
                                                  int64_t now_ms);

/* An id reused by another package name never inherits queued credentials. */
bool request_queue_is_owned_by(const queued_request_t *request, int app, const char *app_name);

/* The slot of the request to make next; -1 when none waits. */
int request_queue_next(const request_queue_t *queue);

/* The request in a slot, NULL for an empty one. */
const queued_request_t *request_queue_at(const request_queue_t *queue, int slot);

/* Takes the request out: made, answered or given up. `served` notes its application as the one
 * served last. */
void request_queue_drop(request_queue_t *queue, int slot, bool served);

/* A request that has waited longer than `wait_ms`, oldest first; -1 when none has, and then
 * *recheck_in_ms is when the first will have (or -1 when nothing waits). */
int request_queue_overdue(const request_queue_t *queue, int64_t now_ms, int64_t wait_ms,
                          int64_t *recheck_in_ms);

bool request_queue_is_empty(const request_queue_t *queue);

/* Requests of applications not among `apps` are removed. */
void request_queue_keep_apps(request_queue_t *queue, const int *apps, int count);

/* What a request carries, unpacked from its block: the URL, then a header at a time. */
const char *request_queue_url(const queued_request_t *request);
const char *request_queue_after(const char *text); /* the next terminated text */

#ifdef __cplusplus
}
#endif
