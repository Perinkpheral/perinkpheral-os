// SPDX-License-Identifier: MIT
#pragma once
#ifdef __APPLE__
#define RTC_NOINIT_ATTR __attribute__((section("__DATA,rtc_noinit")))
#else
#define RTC_NOINIT_ATTR __attribute__((section("rtc_noinit")))
#endif
#define IRAM_ATTR
