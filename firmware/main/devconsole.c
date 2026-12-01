/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "priorities.h"
#include "devconsole.h"

#include <stdio.h>
#include <string.h>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "display.h"
#include "events.h"
#include "log_capture.h"

static const char *TAG = "devconsole";

#define SHORT_PRESS_KEYS "1234"
#define LONG_PRESS_KEYS  "qwer"
#define DUMP_FRAME_KEY   'p'
#define MEMORY_KEY       'm'
#define LOG_KEY          'l'
#define READ_RETRY_MS    100

static int key_index(const char *keys, char key)
{
    const char *found = key != '\0' ? strchr(keys, key) : NULL;
    return found != NULL ? (int)(found - keys) : -1;
}

/* What GET /api/log would send, between two marker lines. */
static void print_log_ring(void)
{
    static char log[LOG_CAPTURE_BYTES + 1];
    log_capture_read(log, sizeof log, NULL);
    printf("LOG BEGIN\n%sLOG END\n", log);
}

static void dump_frame(void *argument)
{
    (void)argument;
    devconsole_dump_frame(display_shown_frame(), DISPLAY_WIDTH, DISPLAY_HEIGHT);
}

static void handle_key(char key)
{
    int button = key_index(SHORT_PRESS_KEYS, key);
    if (button >= 0) {
        events_post_button((uint8_t)button, EVENT_PRESS_SHORT);
        return;
    }
    button = key_index(LONG_PRESS_KEYS, key);
    if (button >= 0) {
        events_post_button((uint8_t)button, EVENT_PRESS_LONG);
        return;
    }
    if (key == DUMP_FRAME_KEY) {
        /* The panel's contents belong to the main event loop: asked there. */
        events_call(dump_frame, NULL);
    } else if (key == LOG_KEY) {
        print_log_ring();
    } else if (key == MEMORY_KEY) {
        /* The main event loop runs on the main task: applications run on its stack. */
        printf("MEMORY free %u least %u host-stack-least %u\n", (unsigned)esp_get_free_heap_size(),
               (unsigned)esp_get_minimum_free_heap_size(),
               (unsigned)uxTaskGetStackHighWaterMark(xTaskGetHandle("main")));
    }
}

static void devconsole_task(void *arg)
{
    (void)arg;
    for (;;) {
        char key;
        if (usb_serial_jtag_read_bytes(&key, 1, portMAX_DELAY) == 1) {
            handle_key(key);
        } else {
            /* Nothing on the other end: do not spin on it. */
            vTaskDelay(pdMS_TO_TICKS(READ_RETRY_MS));
        }
    }
}

void devconsole_dump_frame(const uint8_t *frame, int width, int height)
{
    const int bytes_per_row = width / 8;
    printf("FRAME BEGIN %d %d\n", width, height);
    for (int row = 0; row < height; row++) {
        for (int byte = 0; byte < bytes_per_row; byte++) {
            printf("%02x", frame[row * bytes_per_row + byte]);
        }
        printf("\n");
    }
    printf("FRAME END\n");
}

void devconsole_start(void)
{
    usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    /* A frame dump is 30 KB of text and the main event loop waits while it goes out: a
     * larger buffer shortens the wait. */
    config.tx_buffer_size = 4096;
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&config));
    usb_serial_jtag_vfs_use_driver();

    BaseType_t ok = xTaskCreate(devconsole_task, "devconsole", STACK_DEV_CONSOLE, NULL, PRIORITY_DEV_CONSOLE,
                                NULL);
    configASSERT(ok == pdPASS);
    ESP_LOGW(TAG, "development console is on: 1-4 short, q/w/e/r long, p frame, m memory, l log");
}
