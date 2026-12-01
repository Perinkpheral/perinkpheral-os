/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "low_battery.h"

#include "gfx_icons.h"
#include "words.h"

bool low_battery_ran_empty(int reset_reason)
{
    return reset_reason == LOW_BATTERY_BROWNOUT_RESET;
}

notice_t low_battery_notice(void)
{
    return (notice_t){
        .first = word(WORD_BATTERY),
        .second = word(WORD_DISCHARGED),
        .icon = GFX_ICON_PLUG,
        .ok = "", /* the OK key alone: any press continues */
    };
}
