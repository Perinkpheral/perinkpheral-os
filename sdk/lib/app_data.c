/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * The buffer Perinkpheral OS fills with a piece of a response before it calls
 * app_on_data(). Every application has it, whether it has polls or not.
 */
#include "host_api.h"

uint8_t *app_data_buffer(void)
{
    static uint8_t buffer[HOST_DATA_CHUNK_MAX];
    return buffer;
}
