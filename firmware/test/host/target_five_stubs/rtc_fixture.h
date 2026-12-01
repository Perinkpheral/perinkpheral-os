// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <string.h>
#include "esp_attr.h"

/* ESP-IDF esp_attr.h: RTC_NOINIT_ATTR storage survives a software restart.
 * Keep a section even when a mutant removes every product RTC declaration. */
static RTC_NOINIT_ATTR unsigned char rtc_fixture_sentinel;
#ifdef __APPLE__
extern const unsigned char rtc_fixture_start[] __asm("section$start$__DATA$rtc_noinit");
extern const unsigned char rtc_fixture_end[] __asm("section$end$__DATA$rtc_noinit");
#else
extern const unsigned char rtc_fixture_start[] __asm("__start_rtc_noinit");
extern const unsigned char rtc_fixture_end[] __asm("__stop_rtc_noinit");
#endif
static void rtc_fixture_restart(void *storage, size_t size)
{
    rtc_fixture_sentinel = 1;
    uintptr_t start = (uintptr_t)storage;
    if (start < (uintptr_t)rtc_fixture_start || start + size > (uintptr_t)rtc_fixture_end) {
        memset(storage, 0, size);
    }
    assert(rtc_fixture_sentinel == 1);
}
