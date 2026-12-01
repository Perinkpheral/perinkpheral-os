/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Access for the fetch job to the poller's lock, wake-up and deadline. */
bool poller_task_is_started(void);
void poller_task_lock(void);
void poller_task_unlock(void);
void poller_task_wake(void);
void poller_task_recheck(int64_t milliseconds);
void poller_task_rest(void);
