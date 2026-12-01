/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Mount point of the applications partition. */
#define STORAGE_APPS_ROOT "/apps"

/* Mounts the "apps" partition (LittleFS) at STORAGE_APPS_ROOT. Returns false when it
 * cannot be mounted; the host then runs without applications and erases nothing. */
bool storage_start(void);

bool storage_is_mounted(void);

/* Bytes used (file system overhead included) and total of the applications partition;
 * zeroes while not mounted. */
void storage_usage(size_t *used_bytes, size_t *total_bytes);

/* Leaves an empty file system in the partition, mounted at the next start. */
bool storage_format(void);

#ifdef __cplusplus
}
#endif
