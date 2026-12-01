/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "image_layout.h"

#include "ota_stream.h"

/* The linker places this section right after the application's description, at the
 * same offset in every image: an update is read up to it before any byte is written.
 * APP_PARTITION_TABLE comes from the build, a value derived from partitions.csv. No
 * code references the bytes, so CMakeLists.txt makes the linker keep them. */
const __attribute__((section(".rodata_custom_desc"))) ota_layout_t image_layout = {
    .magic = OTA_LAYOUT_MAGIC,
    .partition_table = APP_PARTITION_TABLE,
};

uint32_t image_layout_partition_table(void)
{
    return image_layout.partition_table;
}
