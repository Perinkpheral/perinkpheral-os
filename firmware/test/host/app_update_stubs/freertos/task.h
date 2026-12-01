/* SPDX-License-Identifier: MIT */
#pragma once
#include "FreeRTOS.h"
typedef struct update_fake_task *TaskHandle_t;
typedef void (*TaskFunction_t)(void *);
BaseType_t xTaskCreate(TaskFunction_t run, const char *name, uint32_t stack, void *argument,
                       UBaseType_t priority, TaskHandle_t *handle);
void       vTaskDelay(TickType_t ticks);
void       vTaskDelete(TaskHandle_t handle);
