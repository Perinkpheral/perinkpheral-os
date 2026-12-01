// SPDX-License-Identifier: MIT
#pragma once
#include "../nvs_fake/esp_err.h"
enum { ESP_ERR_INVALID_STATE = 0x103, ESP_ERR_INVALID_SIZE = 0x104, ESP_ERR_NOT_FOUND = 0x105 };
void test_error_check(esp_err_t result);
#undef ESP_ERROR_CHECK
#define ESP_ERROR_CHECK(result) test_error_check(result)
