/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include "app.h"
#include "appconf.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Services the device gives an application beyond drawing: clock, log, timers, a
 * store of its own. */
const app_services_t *app_host_services(void);

/* Queues an intent for the applications subscribed to it (see "intents" in
 * host_api.h); callable from any task. An intent that does not fit the queue is
 * dropped and logged. */
void app_host_notify_time_changed(void);
void app_host_notify_network_up(void);

/* An alarm was delivered to its application: a recurring one is set for its next
 * time. Runs before the handler so that the handler may cancel it. */
void app_host_alarm_rang(uint32_t app_id, int alarm);
/* Drops the recurrences of applications not listed. */
void app_host_keep_recurring_only(const uint32_t *app_ids, int count);
/* The device was powered up or restarted, not woken from sleep. */
void app_host_notify_started(void);

/* Takes the settings and follows them: whether application greys are dithered, and
 * the time zone. */
void app_host_start(const appconf_t *settings);

#ifdef __cplusplus
}
#endif
