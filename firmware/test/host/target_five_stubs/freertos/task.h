// SPDX-License-Identifier: MIT
#pragma once
#include "FreeRTOS.h"
typedef struct test_task *TaskHandle_t;
TaskHandle_t              xTaskGetCurrentTaskHandle(void);
const char               *pcTaskGetName(TaskHandle_t task);
void                      vTaskDelay(TickType_t ticks);
