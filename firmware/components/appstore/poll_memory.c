/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "poll_memory.h"

bool poll_memory_check(int *checks, bool has_space)
{
    if (has_space) {
        *checks = 0;
        return true;
    }
    (*checks)++;
    return false;
}

bool poll_memory_waited_enough(int *checks, bool (*has_memory)(void))
{
    if (*checks < MEMORY_CHECKS_MAX) {
        return false;
    }
    *checks = 0;
    /* Only the final failure counts as a refusal: the checks before it were waiting. Memory
     * available at the last check is no failure: the caller's next check finds it. */
    return !has_memory();
}
