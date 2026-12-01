/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * The empty battery, seen without measuring it. The battery is always connected; as it runs
 * empty the board's LDO stops holding 3.3 V, and under the radio's load the supply falls below
 * the chip's brownout threshold (about 2.5 V) before the battery's protection cuts the cell
 * (about 2.4 V). The chip restarts with a brownout reset; without the load the voltage
 * recovers and it starts again. A start after a brownout reset therefore says "battery
 * low". Pure.
 */
#pragma once

#include <stdbool.h>

#include "notice.h"

#ifdef __cplusplus
extern "C" {
#endif

/* esp_reset_reason_t's ESP_RST_BROWNOUT; main.c asserts that the values agree. */
#define LOW_BATTERY_BROWNOUT_RESET 9

/* After the notice, how long the start waits for a press before it tries again: on a charger
 * the device recovers by itself. */
#define LOW_BATTERY_WAIT_MS (15 * 60 * 1000)

/* Whether the start after a reset of `reset_reason` (an esp_reset_reason_t) is after the
 * battery ran empty. */
bool low_battery_ran_empty(int reset_reason);

/* The notice the start shows before the radio and the network are started: it stays on the
 * panel when the battery dies, and any button continues. */
notice_t low_battery_notice(void);

#ifdef __cplusplus
}
#endif
