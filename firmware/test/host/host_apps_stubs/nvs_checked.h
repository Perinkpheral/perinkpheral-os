/* SPDX-License-Identifier: MIT */
#pragma once

#include "nvs.h"

/* ESP-IDF nvs.h: erase through a read-only handle is refused. */
#define ESP_ERR_NVS_READ_ONLY      0x1104
#define ESP_ERR_NVS_INVALID_HANDLE 0x1107

/* Storage failure injected before nvs_erase_key changes a record. */
extern esp_err_t host_apps_erase_failure;
