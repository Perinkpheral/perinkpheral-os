/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "status.h"

#include <stdatomic.h>

#include <stdio.h>

#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "deadlines.h"
#include "events.h"
#include "settings.h"
#include "net_time.h"
#include "signal_bars.h"
#include "wifi.h"
#include "units.h"

static SemaphoreHandle_t s_lock;
static status_t          s_last_reported; /* last reported to the host */
static int               s_signal_bars;   /* shown last; SIGNAL_BARS_NONE: none since the connection */

/* The bars of the connection icon. Online, the signal is read (the driver keeps it, the
 * radio sends nothing for it) and moves the bars past the hysteresis. With the radio asleep,
 * and while a wake joins the network again, the bars of the last connection stay: dropped
 * at every wake, the hysteresis would start anew on every poll. A failed attempt or a lost
 * connection (connection_known cleared) drops them; the icon is struck through then. */
static int signal_bars(const wifi_status_t *wifi)
{
    int rssi;
    if (!wifi->is_radio_off && wifi->phase == WIFI_PHASE_ONLINE && wifi_signal(&rssi)) {
        s_signal_bars = signal_bars_next(s_signal_bars, rssi);
    } else if (!wifi->connection_known) {
        s_signal_bars = SIGNAL_BARS_NONE;
    }
    return s_signal_bars != SIGNAL_BARS_NONE ? s_signal_bars : SIGNAL_BARS_FULL;
}

/* True when the user chose the clock in place of the date. */
static bool shows_clock(void)
{
    appconf_t settings;
    settings_read(&settings);
    return settings.header_clock != 0;
}

void status_read(status_t *status)
{
    memset(status, 0, sizeof *status);
    /* With the radio off between polls the icon shows the outcome of the last attempt. */
    wifi_status_t wifi;
    wifi_get_status(&wifi);
    status->wifi_connected = wifi.is_radio_off ? wifi.was_reached : wifi.phase == WIFI_PHASE_ONLINE;
    /* The main event loop and the Wi-Fi task both read; the lock exists from status_start(). */
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        status->signal_bars = signal_bars(&wifi);
        xSemaphoreGive(s_lock);
    } else {
        status->signal_bars = SIGNAL_BARS_FULL;
    }
    status->date_known = net_time_is_known();
    status->shows_clock = shows_clock();
    if (status->date_known) {
        time_t now = (time_t)net_time_now();
        localtime_r(&now, &status->local);
    }
}

/* True when the header content differs: network and its bars, time known, clock or date,
 * and the minute or day shown. */
static bool header_differs(const status_t *one, const status_t *other)
{
    if (one->wifi_connected != other->wifi_connected || one->date_known != other->date_known ||
        one->shows_clock != other->shows_clock) {
        return true;
    }
    if (one->wifi_connected && one->signal_bars != other->signal_bars) {
        return true;
    }
    if (!one->date_known) {
        return false;
    }
    const struct tm *a = &one->local, *b = &other->local;
    bool             same_day = a->tm_year == b->tm_year && a->tm_yday == b->tm_yday;
    return one->shows_clock ? !same_day || a->tm_hour != b->tm_hour || a->tm_min != b->tm_min : !same_day;
}

/* Schedules the date change at the next midnight of the user's zone. */
static void expect_next_day(void)
{
    time_t    now = time(NULL);
    struct tm local;
    if (shows_clock()) {
        /* The header changes every minute. */
        deadlines_set_at(DEADLINE_DATE, 0, 0,
                         (int64_t)(now - now % SECONDS_PER_MINUTE + SECONDS_PER_MINUTE) * MS_PER_SECOND);
        return;
    }
    localtime_r(&now, &local);
    local.tm_mday += 1;
    local.tm_hour = local.tm_min = local.tm_sec = 0;
    local.tm_isdst = -1; /* let mktime() decide DST */
    deadlines_set_at(DEADLINE_DATE, 0, 0, (int64_t)mktime(&local) * MS_PER_SECOND);
}

/* The clock is being set by hand: the check made by the clock change counts as manual
 * too, or a time set within two seconds of the old one waits for the panel's pace. */
static atomic_bool s_set_by_hand;

void status_expect_set(bool expected)
{
    atomic_store(&s_set_by_hand, expected);
}

static void check(event_kind_t kind_to_post)
{
    if (atomic_exchange(&s_set_by_hand, false)) {
        kind_to_post = EVENT_STATUS_SET;
    }
    status_t now;
    status_read(&now);
    expect_next_day();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = header_differs(&now, &s_last_reported);
    s_last_reported = now;
    xSemaphoreGive(s_lock);
    if (changed) {
        event_t event = { .kind = kind_to_post };
        events_post(&event);
    }
}

void status_check(void)
{
    check(EVENT_STATUS_CHANGED);
}

void status_check_set(void)
{
    check(EVENT_STATUS_SET);
}

/* Any setting may change the header: clock or date, zone. */
static void follow_settings(const appconf_t *before, const appconf_t *now)
{
    (void)before;
    (void)now;
    status_check_set(); /* the zone or clock choice may have changed */
}

void status_start(void)
{
    settings_watch(follow_settings);
    s_lock = xSemaphoreCreateMutex();
    configASSERT(s_lock != NULL);
    status_read(&s_last_reported);
    expect_next_day();
}
