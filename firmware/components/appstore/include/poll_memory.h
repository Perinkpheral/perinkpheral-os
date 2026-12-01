/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>

#define MEMORY_CHECK_AGAIN_MS 1000 /* no memory for a session just now */
#define MEMORY_CHECKS_MAX     6
#define FETCH_MEMORY_WAIT_MS  (MEMORY_CHECKS_MAX * MEMORY_CHECK_AGAIN_MS)

/* A TLS session takes about 45 KB while open, with a largest buffer of 16 KB: the sum alone is not
 * enough. The heap service checks both. */

/* A request waits for memory for MEMORY_CHECKS_MAX checks, counted in `*checks`, then fails with no
 * memory: the wait is bounded and always ends in an answer. The caller queries heap availability;
 * the final, counted query runs only after the last check. */
bool poll_memory_check(int *checks, bool has_space);
bool poll_memory_waited_enough(int *checks, bool (*has_memory)(void));
