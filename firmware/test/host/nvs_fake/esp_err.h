/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdlib.h>
typedef int esp_err_t;
enum { ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_NO_MEM = 0x101, ESP_ERR_INVALID_ARG = 0x102 };
static inline const char *esp_err_to_name(esp_err_t error)
{
    return error == ESP_OK ? "OK" : "failed";
}
#define ESP_ERROR_CHECK(x)                                                                                   \
    do {                                                                                                     \
        if ((x) != ESP_OK) {                                                                                 \
            abort();                                                                                         \
        }                                                                                                    \
    } while (0)
