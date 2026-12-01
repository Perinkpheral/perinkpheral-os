// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
enum {
    ESP_PARTITION_TYPE_APP = 0,
    ESP_PARTITION_TYPE_DATA = 1,
    ESP_PARTITION_SUBTYPE_APP_FACTORY = 0,
    ESP_PARTITION_SUBTYPE_APP_OTA_0 = 16,
    ESP_PARTITION_SUBTYPE_DATA_OTA = 0
};
typedef struct {
    unsigned subtype;
    size_t   size, erase_size;
    uint32_t address;
} esp_partition_t;
const esp_partition_t *esp_partition_find_first(int, int, const char *);
const esp_partition_t *esp_ota_get_running_partition(void);
esp_err_t              esp_partition_read(const esp_partition_t *, size_t, void *, size_t);
esp_err_t              esp_partition_write(const esp_partition_t *, size_t, const void *, size_t);
