// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stdint.h>
/* ESP-IDF FreeRTOS Kconfig default, used by firmware/sdkconfig.defaults. */
#define configMAX_TASK_NAME_LEN 16
typedef uint32_t TickType_t;
typedef struct {
    bool held;
} portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED { false }
#define pdMS_TO_TICKS(ms)            ((TickType_t)(ms))
void test_enter_critical(portMUX_TYPE *lock);
void test_exit_critical(portMUX_TYPE *lock);
#define portENTER_CRITICAL(lock) test_enter_critical(lock)
#define portEXIT_CRITICAL(lock)  test_exit_critical(lock)
