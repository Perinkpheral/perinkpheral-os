/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "poll_cooldown.h"

#include <stdbool.h>
#include "units.h"

int64_t poll_cooldown_left_ms(const poll_cooldown_t *cooldowns, uint32_t app, int64_t now_ms)
{
    for (int i = 0; i < POLL_COOLDOWN_MAX; i++) {
        if (cooldowns[i].app == app) {
            int64_t left = cooldowns[i].until_ms - now_ms;
            return left > 0 ? left : 0;
        }
    }
    return 0;
}

void poll_cooldown_set(poll_cooldown_t *cooldowns, uint32_t app, int seconds, int64_t now_ms)
{
    int slot = -1;
    for (int i = 0; i < POLL_COOLDOWN_MAX; i++) {
        if (cooldowns[i].app == app) {
            slot = i;
            break;
        }
        if (slot < 0 && cooldowns[i].until_ms <= now_ms) {
            slot = i;
        }
    }
    if (slot >= 0) {
        int64_t until_ms = now_ms + (int64_t)seconds * MS_PER_SECOND;
        if (cooldowns[slot].app != app || until_ms > cooldowns[slot].until_ms) {
            cooldowns[slot].app = app;
            cooldowns[slot].until_ms = until_ms;
        }
    }
}

void poll_cooldown_keep_only(poll_cooldown_t *cooldowns, const uint32_t *owners, int count)
{
    for (int i = 0; i < POLL_COOLDOWN_MAX; i++) {
        bool installed = false;
        for (int j = 0; j < count; j++) {
            installed = installed || cooldowns[i].app == owners[j];
        }
        if (!installed) {
            cooldowns[i].app = 0;
            cooldowns[i].until_ms = 0;
        }
    }
}

/* The HOST_FAILED_* codes of sdk/host/net.h, which this pure module does not include. */
#define FAILED_NO_ANSWER (-2)
#define FAILED_TIMEOUT   (-5)
#define FAILED_NO_MEMORY (-8)

poll_outcome_t poll_recovery_outcome(int status)
{
    if (status > 0 && status < 400) {
        return POLL_OUTCOME_OK;
    }
    if (status == 408 || status == 429 || status >= 500 || status == FAILED_NO_ANSWER ||
        status == FAILED_TIMEOUT || status == FAILED_NO_MEMORY) {
        return POLL_OUTCOME_RETRY;
    }
    return POLL_OUTCOME_NONE;
}

poll_outcome_t poll_exchange_outcome(int status)
{
    return status == 0 ? POLL_OUTCOME_OK : poll_recovery_outcome(status);
}

uint32_t poll_recovery_delay_ms(int failures)
{
    static const uint32_t DELAYS_MS[POLL_RECOVERY_STEPS] = { 60 * 1000, 5 * 60 * 1000, 15 * 60 * 1000 };
    return failures >= 0 && failures < POLL_RECOVERY_STEPS ? DELAYS_MS[failures] : 0;
}
