/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The Wi-Fi policy without a radio: given what just happened, it says what to do next. Pure,
 * host-tested. */

typedef enum {
    WIFI_PHASE_SETUP,      /* no network is stored: only the setup access point */
    WIFI_PHASE_CONNECTING, /* trying the stored network */
    WIFI_PHASE_ONLINE,
    /* The stored network has not answered for too long: the setup access point is up as well so
     * that the user can correct it, and the device keeps trying. */
    WIFI_PHASE_RESCUE,
    /* No network is stored, on purpose: no access point and no radio. Only a restart leaves it. */
    WIFI_PHASE_OFF,
} wifi_phase_t;

typedef enum {
    WIFI_EVENT_STARTED,
    WIFI_EVENT_CONNECTED,    /* associated and has an address */
    WIFI_EVENT_DISCONNECTED, /* lost the network, or an attempt failed */
    /* An access point refused the attempt and another point of the network is untried. */
    WIFI_EVENT_POINT_REFUSED,
    WIFI_EVENT_RESCUE_DUE, /* no usable address before the rescue deadline */
    WIFI_EVENT_RETRY_DUE,  /* the pause asked for in the last answer is over */
} wifi_plan_event_t;

typedef struct {
    bool     start_access_point;
    bool     stop_access_point;
    bool     connect;      /* start an attempt now */
    uint32_t rescue_in_ms; /* independent of disconnects and retry backoff */
    uint32_t retry_in_ms;  /* then say WIFI_EVENT_RETRY_DUE after this long; 0: no */
} wifi_plan_actions_t;

typedef struct {
    wifi_phase_t phase;
    bool         has_network;     /* a network is stored */
    int64_t      trying_since_ms; /* when the current run of failures began */
    int          failed_attempts; /* in that run */
    uint32_t     access_point_retry_ms;
} wifi_plan_t;

/* `is_off`: the user turned Wi-Fi off. A stored network takes precedence: firmware without this
 * state may have stored one since. */
void wifi_plan_init(wifi_plan_t *plan, bool has_network, bool is_off);

wifi_plan_actions_t wifi_plan_step(wifi_plan_t *plan, wifi_plan_event_t event, int64_t now_ms);

/* The driver reports whether the requested access point started. Returns
 * the delay before another WIFI_EVENT_RESCUE_DUE, or 0 on success. */
uint32_t wifi_plan_access_point_result(wifi_plan_t *plan, bool started);

/* The setup access point is up in this phase. */
bool wifi_phase_has_access_point(wifi_phase_t phase);

/* The radio is wanted in this phase: false only with Wi-Fi off. */
bool wifi_phase_has_radio(wifi_phase_t phase);

#ifdef __cplusplus
}
#endif
