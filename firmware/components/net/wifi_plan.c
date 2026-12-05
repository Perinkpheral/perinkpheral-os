/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "wifi_plan.h"

#define FIRST_RETRY_MS   2000
#define LONGEST_RETRY_MS (30 * 1000)
#define RESCUE_AFTER_MS  (120 * 1000)
#define RESCUE_RETRY_MS  (60 * 1000)

void wifi_plan_init(wifi_plan_t *plan, bool has_network, bool is_off)
{
    plan->phase = is_off && !has_network ? WIFI_PHASE_OFF : WIFI_PHASE_SETUP;
    plan->has_network = has_network;
    plan->trying_since_ms = 0;
    plan->failed_attempts = 0;
    plan->access_point_retry_ms = 0;
}

uint32_t wifi_plan_access_point_result(wifi_plan_t *plan, bool started)
{
    if (started || !wifi_phase_has_access_point(plan->phase)) {
        plan->access_point_retry_ms = 0;
    } else if (plan->access_point_retry_ms == 0) {
        plan->access_point_retry_ms = FIRST_RETRY_MS;
    } else {
        uint32_t next_ms = plan->access_point_retry_ms * 2;
        plan->access_point_retry_ms = next_ms < LONGEST_RETRY_MS ? next_ms : LONGEST_RETRY_MS;
    }
    return plan->access_point_retry_ms;
}

bool wifi_phase_has_access_point(wifi_phase_t phase)
{
    return phase == WIFI_PHASE_SETUP || phase == WIFI_PHASE_RESCUE;
}

bool wifi_phase_has_radio(wifi_phase_t phase)
{
    return phase != WIFI_PHASE_OFF;
}

/* 2 s, 4 s, 8 s ... and no longer than half a minute. */
static uint32_t pause_before_attempt(int failed_attempts)
{
    uint32_t pause_ms = FIRST_RETRY_MS;
    for (int attempt = 1; attempt < failed_attempts && pause_ms < LONGEST_RETRY_MS; attempt++) {
        pause_ms *= 2;
    }
    return pause_ms < LONGEST_RETRY_MS ? pause_ms : LONGEST_RETRY_MS;
}

static void begin_trying(wifi_plan_t *plan, int64_t now_ms)
{
    plan->phase = WIFI_PHASE_CONNECTING;
    plan->trying_since_ms = now_ms;
    plan->failed_attempts = 0;
}

static wifi_plan_actions_t on_disconnected(wifi_plan_t *plan, int64_t now_ms)
{
    wifi_plan_actions_t actions = { 0 };
    if (plan->phase == WIFI_PHASE_ONLINE) {
        /* It worked a moment ago: try again at once. */
        begin_trying(plan, now_ms);
        actions.connect = true;
        actions.rescue_in_ms = RESCUE_AFTER_MS;
        return actions;
    }
    plan->failed_attempts++;
    if (plan->phase == WIFI_PHASE_CONNECTING && now_ms - plan->trying_since_ms >= RESCUE_AFTER_MS) {
        plan->phase = WIFI_PHASE_RESCUE;
        actions.start_access_point = true;
    }
    actions.retry_in_ms = plan->phase == WIFI_PHASE_RESCUE ? RESCUE_RETRY_MS
                                                           : pause_before_attempt(plan->failed_attempts);
    return actions;
}

wifi_plan_actions_t wifi_plan_step(wifi_plan_t *plan, wifi_plan_event_t event, int64_t now_ms)
{
    wifi_plan_actions_t actions = { 0 };
    if (plan->phase == WIFI_PHASE_OFF) {
        return actions;
    }
    if (!plan->has_network) {
        /* Nothing to connect to: the access point from the start, and nothing else. */
        actions.start_access_point = event == WIFI_EVENT_STARTED ||
                                     (event == WIFI_EVENT_RESCUE_DUE && plan->access_point_retry_ms > 0);
        return actions;
    }
    switch (event) {
    case WIFI_EVENT_STARTED:
        begin_trying(plan, now_ms);
        actions.connect = true;
        actions.rescue_in_ms = RESCUE_AFTER_MS;
        break;
    case WIFI_EVENT_CONNECTED:
        actions.stop_access_point = wifi_phase_has_access_point(plan->phase);
        plan->phase = WIFI_PHASE_ONLINE;
        plan->failed_attempts = 0;
        plan->access_point_retry_ms = 0;
        break;
    case WIFI_EVENT_DISCONNECTED:
        actions = on_disconnected(plan, now_ms);
        break;
    case WIFI_EVENT_RESCUE_DUE:
        if (plan->phase == WIFI_PHASE_CONNECTING && now_ms - plan->trying_since_ms >= RESCUE_AFTER_MS) {
            plan->phase = WIFI_PHASE_RESCUE;
            actions.start_access_point = true;
        } else if (plan->phase == WIFI_PHASE_RESCUE && plan->access_point_retry_ms > 0) {
            actions.start_access_point = true;
        }
        break;
    case WIFI_EVENT_POINT_REFUSED:
        /* The network is there; one of its points is not. The next point is tried without a
         * pause and without lengthening the pauses of the run. */
        if (plan->phase == WIFI_PHASE_ONLINE) {
            actions = on_disconnected(plan, now_ms);
            break;
        }
        if (plan->phase == WIFI_PHASE_CONNECTING && now_ms - plan->trying_since_ms >= RESCUE_AFTER_MS) {
            plan->phase = WIFI_PHASE_RESCUE;
            actions.start_access_point = true;
        }
        actions.connect = true;
        break;
    case WIFI_EVENT_RETRY_DUE:
        /* A pause that ran out after the network came back is meaningless. */
        actions.connect = plan->phase != WIFI_PHASE_ONLINE;
        break;
    }
    return actions;
}
