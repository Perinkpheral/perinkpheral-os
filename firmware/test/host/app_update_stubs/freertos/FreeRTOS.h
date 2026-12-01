/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
typedef int      BaseType_t;
typedef uint32_t TickType_t;
typedef unsigned UBaseType_t;
#define pdPASS            1
#define pdFAIL            0
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
