/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app_manifest.h"
#include "catalog.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The polls of the installed applications: what pace each keeps, and which are waiting to be
 * asked now, one request at a time, the one waiting longest first. When a poll's time comes
 * is a deadline like any other and is not kept here; this says only how far the next one is.
 * Pure, host-tested. */

/* Every poll of the most applications a device holds: one left out would never run, silently. */
#define POLL_SCHEDULE_MAX (CATALOG_INSTALLED_MAX * APP_POLLS_MAX)

typedef struct {
    int      app;  /* whose poll: the application's id, as the caller has it */
    int      poll; /* its number in that application's manifest */
    uint32_t every_ms;
    bool     manual;
    bool     is_wanted; /* due by its interval, or requested */
    /* A deferred poll_run() or changed interval already set a deadline: the round under way and
     * reconnect retries must leave it there. */
    bool     is_due_soon;
    bool     failed_for_network;
    uint32_t wanted_order; /* of several that are wanted, the first to become so goes first */
} poll_entry_t;

typedef struct {
    poll_entry_t entries[POLL_SCHEDULE_MAX];
    int          count;
    uint32_t     floor_ms; /* no poll comes closer to its last than this; 0: no floor */
    uint32_t     next_order;
} poll_schedule_t;

void poll_schedule_init(poll_schedule_t *schedule);

/* A pace read from a setting: 0 stays unset, positive values are clamped to the supported range
 * before they enter the schedule. */
uint32_t poll_schedule_normalize_interval(uint32_t every_s);

/* A new poll. `first_in_ms` is how long until its first run: first runs are spread out so a
 * device with many applications does not ask for everything at once. Manual entries are kept
 * for explicit requests and reconnect retries; callers give them no first deadline. False when the
 * schedule is full. */
bool poll_schedule_add(poll_schedule_t *schedule, int app, int poll, uint32_t every_s, bool manual,
                       uint32_t *first_in_ms);

/* Whether the poll is scheduled. */
bool poll_schedule_has(const poll_schedule_t *schedule, int app, int poll);

/* Whether this poll is already waiting for dispatch. */
bool poll_schedule_is_wanted(const poll_schedule_t *schedule, int app, int poll);

/* Removes the polls of every application not among `apps`: they were removed. The others stay as
 * they are. */
void poll_schedule_keep_only(poll_schedule_t *schedule, const int *apps, int app_count);

/* How far the poll's next run is from its last: what it asked for, or the floor when that is
 * more. Counted from when it was answered, not from when it should have run, so a device that
 * slept through several periods does not catch up with a burst. 0: a manual or unknown poll. */
uint32_t poll_schedule_pace_ms(const poll_schedule_t *schedule, int app, int poll);

/* The least any poll may be from its last, whatever it asks for (the device is saving power); 0
 * removes the floor. The polls keep the pace they asked for and get it back with the floor gone. */
void poll_schedule_set_floor(poll_schedule_t *schedule, uint32_t floor_s);

/* Sets a poll interval other than the manifest's, e.g. one the server returned. The manifest
 * limits hold (APP_POLL_EVERY_MIN_S, APP_POLL_EVERY_MAX_S). False when there is no such poll, it
 * is manual or the interval is out of range. `is_another` is true when the interval changed:
 * setting the current interval changes nothing, and an application sets it on every load. */
bool poll_schedule_set_interval(poll_schedule_t *schedule, int app, int poll, uint32_t every_s,
                                bool *is_another);

/* The poll is to be asked now: its time has come, or the application asked. One that is
 * wanted already keeps its place. False when there is no such poll. */
bool poll_schedule_want(poll_schedule_t *schedule, int app, int poll);

/* Every automatic poll of that application: its settings changed, and what it shows was fetched
 * with the old ones. */
void poll_schedule_want_of(poll_schedule_t *schedule, int app);

/* Retries transport failures when an address is obtained. Already wanted polls keep their
 * place; deferred calls and changed intervals keep their deadlines. */
void poll_schedule_network_is_back(poll_schedule_t *schedule);

void poll_schedule_network_failed(poll_schedule_t *schedule, int app, int poll);

/* The poll to ask next, or NULL when none is wanted. */
const poll_entry_t *poll_schedule_next_wanted(const poll_schedule_t *schedule);

/* The poll was taken to be asked: it is not wanted any more, and a deferred deadline from before it
 * is spent. */
void poll_schedule_answered(poll_schedule_t *schedule, int app, int poll);

/* A deferred poll_run() or changed interval set a deadline: the round under way and
 * reconnect retries leave it there. False when there is no such poll. */
bool poll_schedule_due_soon(poll_schedule_t *schedule, int app, int poll);

/* Whether a caller set a deadline since the poll was last taken: then the round that ends does not
 * set its next deadline. */
bool poll_schedule_is_due_soon(const poll_schedule_t *schedule, int app, int poll);

#ifdef __cplusplus
}
#endif
