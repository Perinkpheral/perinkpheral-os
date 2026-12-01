// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
typedef struct {
    uint32_t magic_word, secure_version, reserved1[2];
    char     version[32], project_name[32];
    uint8_t  rest[176];
} esp_app_desc_t;
