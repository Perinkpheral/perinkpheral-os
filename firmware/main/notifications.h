/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "wm.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The notifications applications post: which one is on the screen, when it leaves and when
 * the next one is shown. The firmware and the simulator run this same code; each gives it
 * its window manager, its deliveries and its one deadline. Pure, on the main event loop. */

typedef struct {
    wm_t *wm;
    /* An answer in pieces has the screen: nothing is shown or closed until it is back. */
    bool (*is_delivering)(void);
    /* The one deadline of the shown notification: set replaces it, due calls
     * notifications_time_out(). */
    void (*set_deadline)(int64_t in_ms);
    void (*cancel_deadline)(void);
} notifications_host_t;

void notifications_start(const notifications_host_t *host);

/* Queues a notification. `source` is the posting application's title, in the header while it
 * is shown; `timeout_s` dismisses it that long after it is shown, 0 keeps it until a press.
 * Returns false when the queue is full. */
bool notifications_post(const char *first, const char *second, const char *detail, int icon,
                        const char *source, int timeout_s);

/* After every event: a dismissed notification leaves and the next one is shown. Never from
 * inside a scene's handler. */
void notifications_after_event(void);

/* The deadline of the shown notification is due: it is dismissed as by a press. */
void notifications_time_out(void);

/* A press of the user's: notifications held back since their long BACK may show again. */
void notifications_record_press(void);

/* Around the long BACK that takes the screen home: a notification posted on the way, by
 * app_on_blur or app_on_terminate, shows at the next press. */
void notifications_record_going_home(bool is_going);

#ifdef __cplusplus
}
#endif
