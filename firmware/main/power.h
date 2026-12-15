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

/* Power profile. Plugged: the radio is always on and the chip never sleeps. Saving
 * (battery): the chip light-sleeps whenever nothing runs (memory and picture are kept;
 * a timer or any button wakes it) and the radio is on only while a poll or the user
 * needs it; the user gets it for a while after a press. The profile is a setting,
 * nothing is measured. */

/* Minimum distance between polls while saving. */
#define POWER_SAVING_POLL_MIN_S 300

/* Reachable period after a press and after power-up. */
#define POWER_AWAKE_AFTER_PRESS_MS (2 * 60 * 1000)

/* `changed` is called, from whichever task the change happens in, when the device
 * becomes or stops being reachable by a person: always while plugged, only for the
 * awake period after a press while saving. Call before power_start(). */
void power_on_reachable(void (*changed)(bool is_reachable));

/* The user's choice. Whether the device saves follows from it, and from the cable with
 * POWER_AUTO. */
typedef enum {
    POWER_NEVER,  /* plugged in: the radio always on */
    POWER_ALWAYS, /* saving whatever it is plugged into */
    POWER_AUTO,   /* saving unless a computer is on the USB cable; a charger is
                     indistinguishable from the battery */
} power_mode_t;

/* Call once, after Wi-Fi has started. */
void power_start(power_mode_t mode);

/* Applies a changed setting. Any task. */
void power_set_mode(power_mode_t mode);

/* Handles DEADLINE_POWER_CHECK: checks the cable. Returns true when the saving state
 * changed. Main event loop. */
bool power_check(void);

bool power_is_saving(void);

/* Holds the radio on until the matching release; holds are counted. Both calls do
 * nothing in the plugged profile. Any task. */
void power_hold_radio(void);
void power_release_radio(void);

/* Records a button press: the user is present. Any task. */
void power_record_press(void);

/* Handles DEADLINE_AWAKE_WINDOW: the awake period after a press is over. */
void power_awake_period_ended(void);

/* The caller's work runs at full processor speed until power_work_end(). Counted: every begin is
 * matched by an end. Power saving lets the processor slow down only between works; a task that
 * waits (a queue, the panel's BUSY) ends its work first. Called after power_start(). */
void power_work_begin(void);
void power_work_end(void);

#ifdef __cplusplus
}
#endif
