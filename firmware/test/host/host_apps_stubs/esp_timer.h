/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>

/* Uptime is supplied by the case, with no wall clock or sleeping. */
int64_t esp_timer_get_time(void);
