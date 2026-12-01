/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdint.h>
typedef int      BaseType_t;
typedef uint32_t TickType_t;
#define pdTRUE            1
#define pdFALSE           0
#define portMAX_DELAY     UINT32_MAX
/* AGENTS.md, Board and system: CONFIG_FREERTOS_HZ=1000. */
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
void power_fake_assert(int condition, const char *expression);
#define configASSERT(condition) power_fake_assert(!!(condition), #condition)
