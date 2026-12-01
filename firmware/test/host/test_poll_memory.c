/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "poll_memory.h"
#include "tinytest.h"

static int  checks, counted;
static bool space;

static bool counted_check(void)
{
    CHECK(checks == 0); /* The next waiting period starts before the counted query. */
    counted++;
    return space;
}

int main(void)
{
    for (int recovers = 0; recovers <= 1; recovers++) {
        checks = counted = 0;
        space = recovers;
        for (int look = 1; look <= MEMORY_CHECKS_MAX; look++) {
            CHECK(!poll_memory_check(&checks, false));
            CHECK(poll_memory_waited_enough(&checks, counted_check) ==
                  (look == MEMORY_CHECKS_MAX && !recovers));
            CHECK(counted == (look == MEMORY_CHECKS_MAX));
        }
        CHECK(checks == 0 && counted == 1);
        CHECK(!poll_memory_check(&checks, false));
        CHECK(poll_memory_check(&checks, true));
        CHECK(!poll_memory_waited_enough(&checks, counted_check));
        CHECK(checks == 0 && counted == 1);
    }
    REPORT();
}
