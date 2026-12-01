/* SPDX-License-Identifier: MIT */
#pragma once

#include "FreeRTOS.h"
typedef struct power_fake_mutex *SemaphoreHandle_t;
SemaphoreHandle_t                xSemaphoreCreateMutex(void);
BaseType_t                       xSemaphoreTake(SemaphoreHandle_t mutex, TickType_t wait);
BaseType_t                       xSemaphoreGive(SemaphoreHandle_t mutex);
