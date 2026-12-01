/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdio.h>
#define ESP_LOGW(tag, ...)                                                                                   \
    do {                                                                                                     \
        (void)(tag);                                                                                         \
        if (0) {                                                                                             \
            fprintf(stderr, __VA_ARGS__);                                                                    \
        }                                                                                                    \
    } while (0)
#define ESP_LOGI ESP_LOGW
