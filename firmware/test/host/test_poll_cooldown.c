/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "poll_cooldown.h"
#include "tinytest.h"

#include <limits.h>

int main(void)
{
    poll_cooldown_t cooldowns[POLL_COOLDOWN_MAX] = { 0 };
    CHECK(poll_cooldown_left_ms(cooldowns, 1, 100) == 0);
    poll_cooldown_set(cooldowns, 1, 60, 100);
    CHECK(poll_cooldown_left_ms(cooldowns, 1, 101) == 59999);
    CHECK(poll_cooldown_left_ms(cooldowns, 2, 101) == 0);
    poll_cooldown_set(cooldowns, 1, 1, 1000);
    CHECK(poll_cooldown_left_ms(cooldowns, 1, 1000) == 59100);
    poll_cooldown_set(cooldowns, 1, 90, 1000);
    CHECK(poll_cooldown_left_ms(cooldowns, 1, 1000) == 90000);
    CHECK(poll_cooldown_left_ms(cooldowns, 1, 91000) == 0);
    CHECK(poll_cooldown_left_ms(cooldowns, 1, 91001) == 0);

    for (int i = 0; i < POLL_COOLDOWN_MAX; i++) {
        cooldowns[i] = (poll_cooldown_t){ .app = (uint32_t)i + 1, .until_ms = 10000 };
    }
    poll_cooldown_set(cooldowns, 999, 60, 100);
    CHECK(poll_cooldown_left_ms(cooldowns, 999, 100) == 0);
    /* An earlier expired slot must not shadow the same application later. */
    cooldowns[0].until_ms = 100;
    poll_cooldown_set(cooldowns, POLL_COOLDOWN_MAX, 60, 100);
    CHECK(cooldowns[0].app == 1);
    CHECK(poll_cooldown_left_ms(cooldowns, POLL_COOLDOWN_MAX, 100) == 60000);
    poll_cooldown_set(cooldowns, 999, INT_MAX, 100);
    CHECK(poll_cooldown_left_ms(cooldowns, 999, 100) == (int64_t)INT_MAX * 1000);
    uint32_t owners[] = { 999, POLL_COOLDOWN_MAX };
    poll_cooldown_keep_only(cooldowns, owners, 2);
    CHECK(poll_cooldown_left_ms(cooldowns, 2, 100) == 0);
    CHECK(poll_cooldown_left_ms(cooldowns, 999, 100) == (int64_t)INT_MAX * 1000);
    poll_cooldown_keep_only(cooldowns, NULL, 0);
    CHECK(poll_cooldown_left_ms(cooldowns, 999, 100) == 0);
    /* An answered exchange has no status: 0 is an answer for it, and silence for a request. */
    CHECK(poll_exchange_outcome(0) == POLL_OUTCOME_OK && poll_recovery_outcome(0) == POLL_OUTCOME_NONE);
    CHECK(poll_exchange_outcome(-3) == poll_recovery_outcome(-3));
    REPORT();
}
