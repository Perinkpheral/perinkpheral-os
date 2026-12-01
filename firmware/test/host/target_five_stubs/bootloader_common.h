// SPDX-License-Identifier: MIT
#pragma once
#include "esp_ota_ops.h"
#define ESP_IMAGE_APPLICATION 0
esp_err_t bootloader_common_check_chip_validity(const esp_image_header_t *, int);
