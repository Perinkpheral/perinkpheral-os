/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

/* Priorities of every task of the firmware. A number is a FreeRTOS priority: the larger runs first.
 *
 * Rule: what keeps the radio alive comes first, then what the user sees and touches, then what is
 * computed. A task that only computes runs under the host loop. A new task is given its tier here
 * before it is written.
 *
 * Tier          Task                 Priority  Stack, bytes
 * ------------  -------------------  --------  ------------
 * network       Wi-Fi (ESP-IDF)      23        fixed by ESP-IDF
 *               esp_timer (ESP-IDF)  22
 *               events (ESP-IDF)     20
 *               TCP/IP (ESP-IDF)     18
 * input         buttons              10        3072
 * screen        host loop             6        12288 (the main task: sdkconfig)
 * servers       web server            5        6144
 *               wifi plan             5        4096
 * background    poller                4        8192  the TLS handshake runs on it
 *               ota probation         4        3072
 *               captive DNS           4        3072
 * the rest      development console   2        3072
 *               mDNS (sdkconfig)      1
 *
 * A stack is allocated from the heap for the lifetime of its task: 30 KB in total, always.
 *
 * All interrupts share one level; a handler only hands off. Events have two queues and the host
 * loop takes input first (main/events.c). */

#define PRIORITY_NETWORK_LEAST 18 /* ESP-IDF TCP/IP task */

#define PRIORITY_INPUT       10
#define PRIORITY_HOST_LOOP   6
#define PRIORITY_SERVER      5
#define PRIORITY_BACKGROUND  4
#define PRIORITY_DEV_CONSOLE 2

#define STACK_BUTTONS       3072
#define STACK_WEB_SERVER    6144
#define STACK_WEB_WAITS     6144 /* stack of a web server handler while it waits */
#define STACK_WIFI_PLAN     4096
#define STACK_POLLER        8192
#define STACK_OTA_PROBATION 3072
#define STACK_CAPTIVE_DNS   3072
#define STACK_DEV_CONSOLE   3072
#define STACK_APP_UPDATE    6144 /* allocated only during a catalog update pass */

_Static_assert(PRIORITY_NETWORK_LEAST > PRIORITY_INPUT && PRIORITY_INPUT > PRIORITY_HOST_LOOP &&
                   PRIORITY_HOST_LOOP > PRIORITY_SERVER && PRIORITY_SERVER > PRIORITY_BACKGROUND &&
                   PRIORITY_BACKGROUND > PRIORITY_DEV_CONSOLE,
               "the tiers keep their order");
