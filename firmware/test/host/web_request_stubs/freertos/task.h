/* SPDX-License-Identifier: MIT */
#pragma once
#include "../../nvs_fake/freertos/task.h"
typedef void *TaskHandle_t;
#define pdPASS 1
int  xTaskCreate(void (*action)(void *), const char *name, unsigned stack, void *argument, unsigned priority,
                 TaskHandle_t *handle);
void vTaskDelete(void *task);
