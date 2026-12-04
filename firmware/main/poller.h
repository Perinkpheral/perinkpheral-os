/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "app.h"
#include "app_delivery.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Background polling: the host fetches every poll of every installed application when
 * due, one request at a time, and hands the answer to the main event loop for the
 * application.
 *
 * A poll with "pick" is read to the end, the connection is closed and the application
 * gets the values in one call. Any other answer is delivered in pieces of up to a
 * kilobyte while the connection is open; the host never holds it whole. */

/* Reads the polls of the installed applications and starts the task.
 * Call after launcher_start(). */
void poller_start(void);

/* Handles DEADLINE_POLL: the poll is due. */
void poller_poll_is_due(uint32_t app, int poll);

/* The application taking the answer to `request` in pieces was unloaded before its end.
 * An automatic GET or HEAD poll is repeated in a minute, or at its shorter pace; other
 * methods keep their normal pace. Manual polls need another poll_run(). Main event
 * loop. */
void poller_answer_was_abandoned(const char *app_name, int request);

/* Handles DEADLINE_POLLER_CHECK: the poller re-examines its schedule. */
void poller_check(void);

/* The network is back: retries requested transport failures. */
void poller_network_is_back(void);
void poller_network_is_down(void);

/* Takes the new list of installed applications. State of applications still installed
 * stays, state of removed ones is dropped, polls of new ones are scheduled. Main event
 * loop. */
void poller_reload(void);

/* The device is stopping: no further network requests. */
void poller_hold(void);

/* The power profile changed: the minimum distance between polls changes; the rest of the
 * schedule is untouched. */
void poller_reschedule(void);

/* The application's settings changed: fetches its automatic polls now instead of when
 * due. Any task. */
void poller_hurry(const char *app_name);

/* Runs one poll of an application now; false when it has no such poll. Any task. */
bool poller_poll_now(const char *app_name, int poll);

/* Queues a request the application makes itself, answered under the tag it carries.
 * Returns HOST_OK or a HOST_ERR_*. */
int32_t poller_request(const char *app_name, const app_request_t *request);

/* Sets a persistent interval override from application code, or 0 to remove it and
 * resume the manifest's or the setting's interval. Returns HOST_OK, HOST_ERR_ARGUMENT or HOST_ERR_FAILED. */
int32_t poller_set_interval(const char *app_name, int poll, uint32_t every_s);

/* Fetches `url` on the poller's task (the one with the stack for TLS), passes the answer
 * to `take` in pieces on that task and waits until done. `take` returns false to stop.
 * Returns false when the request could not be made, broke off, was stopped or the answer
 * exceeded max_bytes. *http_status is the server's status, HOST_FAILED_NO_MEMORY if
 * admission failed, HOST_FAILED_NO_ANSWER/HOST_FAILED_TIMEOUT for an interrupted body,
 * or 0 when there is no answer. One caller at a time, outside the poller and the main
 * event loop. */
typedef bool (*poller_take_fn)(void *context, const uint8_t *piece, size_t length);
bool poller_fetch(const char *url, size_t max_bytes, poller_take_fn take, void *context, int *http_status);

#ifdef __cplusplus
}
#endif
