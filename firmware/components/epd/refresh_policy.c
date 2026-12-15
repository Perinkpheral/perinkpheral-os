/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "refresh_policy.h"

void refresh_policy_init(refresh_policy_t *p)
{
    p->shown = false;
    p->last_ms = 0;
    p->data_shown = false;
    p->last_data_ms = 0;
    p->partials = 0;
    p->last_full_ms = 0;
}

/* The earliest time a refresh for this reason may come; a moment in the past means now. */
static int64_t allowed_at_ms(const refresh_policy_t *p, const refresh_policy_cfg_t *cfg, refresh_reason_t why)
{
    switch (why) {
    case REFRESH_FOR_KEEPALIVE:
        /* Counted from the last blink, not the last refresh: a clock that changes every minute
         * would otherwise postpone it for ever. */
        return p->last_full_ms + (int64_t)cfg->keepalive_ms;
    case REFRESH_FOR_BUTTON:
        return p->last_ms + (int64_t)cfg->min_button_ms;
    case REFRESH_FOR_ROW:
        return p->last_ms + REFRESH_OF_ROW_MIN_MS;
    case REFRESH_FOR_REQUEST:
    case REFRESH_FOR_CLEAN:
        return p->last_ms + REFRESH_ON_REQUEST_MIN_MS;
    case REFRESH_FOR_SWITCH:
        return p->last_ms;
    case REFRESH_FOR_DATA:
        break;
    }
    /* Data refreshes are spaced from one another, not from user actions: a clock opened 20 s past
     * the minute still shows the next minute when it begins. REFRESH_DATA_EARLY_MS early counts as
     * on time: a once-a-minute refresh is not exact to the millisecond. */
    if (!p->data_shown) {
        return p->last_ms;
    }
    return p->last_data_ms + (int64_t)cfg->min_data_ms - REFRESH_DATA_EARLY_MS;
}

refresh_kind_t refresh_policy_decide(const refresh_policy_t *p, const refresh_policy_cfg_t *cfg,
                                     refresh_reason_t why, int64_t now_ms)
{
    /* The first image must be full: it fills the RAM that partial updates compare against. */
    if (!p->shown || why == REFRESH_FOR_SWITCH) {
        return REFRESH_FULL;
    }
    if (now_ms < allowed_at_ms(p, cfg, why)) {
        return REFRESH_NONE;
    }
    if (why == REFRESH_FOR_KEEPALIVE || why == REFRESH_FOR_CLEAN) {
        return REFRESH_FULL;
    }
    if (why == REFRESH_FOR_ROW) {
        /* Partial refreshes still count: the first refresh outside the row finds the full one
         * overdue and cleans the panel. */
        return REFRESH_PARTIAL;
    }
    return p->partials >= cfg->full_every ? REFRESH_FULL : REFRESH_PARTIAL;
}

uint32_t refresh_policy_wait_ms(const refresh_policy_t *p, const refresh_policy_cfg_t *cfg,
                                refresh_reason_t why, int64_t now_ms)
{
    if (!p->shown || why == REFRESH_FOR_SWITCH) {
        return 0;
    }
    int64_t at_ms = allowed_at_ms(p, cfg, why);
    return at_ms > now_ms ? (uint32_t)(at_ms - now_ms) : 0;
}

bool refresh_policy_expects_more(refresh_reason_t why)
{
    return why != REFRESH_FOR_DATA && why != REFRESH_FOR_KEEPALIVE;
}

void refresh_policy_record(refresh_policy_t *p, refresh_kind_t kind, refresh_reason_t why, int64_t now_ms)
{
    if (kind == REFRESH_NONE) {
        return;
    }
    p->shown = true;
    p->last_ms = now_ms;
    if (why == REFRESH_FOR_DATA) {
        p->data_shown = true;
        p->last_data_ms = now_ms;
    }
    p->partials = kind == REFRESH_FULL ? 0 : p->partials + 1;
    if (kind == REFRESH_FULL) {
        p->last_full_ms = now_ms;
    }
}
