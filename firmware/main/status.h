/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#include <time.h>

/* Inputs of the header's host part; header_compose() turns them into text. */
typedef struct {
    bool      wifi_connected; /* has an address, or last joined successfully before radio sleep */
    int       signal_bars;    /* 1-3 while connected: the bars of the connection icon */
    bool      date_known;
    bool      shows_clock; /* the time where the date stands */
    struct tm local;       /* the user's local time, when it is known */
} status_t;

/* Watches what the header shows (network, date) and posts EVENT_STATUS_CHANGED on a
 * change. */
void status_start(void);

void status_read(status_t *status);

/* Checks for a header change and reports it. Any task. */
void status_check(void);

/* As status_check() after the clock was set or a setting saved: the change is shown at
 * once, not at the panel's data pace, because the user waits for it. */
void status_check_set(void);

/* Called before the clock is set by hand: the next check, from any caller, is shown at
 * once. Pass false to cancel when the clock was not set. */
void status_expect_set(bool expected);

#ifdef __cplusplus
}
#endif
