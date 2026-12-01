/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * The start after the battery ran empty (low_battery.c): which resets mean it, and the notice.
 */
#include "../../main/low_battery.h"

#include "gfx_icons.h"
#include "tinytest.h"
#include "words.h"

/* esp_reset_reason_t of ESP-IDF 5.5 */
enum { POWER_ON = 1, SOFTWARE = 3, PANIC = 4, TASK_WATCHDOG = 6, BROWNOUT = 9, USB = 11 };

int main(void)
{
    /* Only a brownout reset: a restart, a crash, a watchdog, USB flashing or power-on are not. */
    CHECK(low_battery_ran_empty(BROWNOUT));
    CHECK(!low_battery_ran_empty(POWER_ON) && !low_battery_ran_empty(SOFTWARE) &&
          !low_battery_ran_empty(PANIC));
    CHECK(!low_battery_ran_empty(TASK_WATCHDOG) && !low_battery_ran_empty(USB));

    /* "Battery low" with the plug: connect the charger. OK continues; no BACK, no strokes. */
    words_use("en");
    notice_t notice = low_battery_notice();
    CHECK_STR(notice.first, "Battery");
    CHECK_STR(notice.second, "low");
    CHECK(notice.icon == GFX_ICON_PLUG && notice.detail == NULL);
    CHECK_STR(notice.ok, "");
    CHECK(notice.back == NULL && !notice.is_working);
    words_use("ru");
    notice = low_battery_notice();
    CHECK_STR(notice.first, "Батарея");
    CHECK_STR(notice.second, "разряжена");
    words_use("en");
    REPORT();
}
