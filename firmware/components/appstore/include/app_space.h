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

/* Space for applications, independent of flash: where a module goes in the code partition, and
 * whether the files promised to the applications that write still fit. Pure, host-tested. */

/* Code: modules in whole sectors, each in one piece */

/* A module in the partition: its first sector and how many it takes. */
typedef struct {
    int start;
    int sectors;
} app_space_extent_t;

/* The first sector of the lowest free run of `needed` sectors in a partition of `total`,
 * the extents in it sorted by start; -1 when there is no such run. */
int app_space_first_fit(const app_space_extent_t *taken, int count, int total, int needed);

/* How many sectors no extent takes. */
int app_space_free(const app_space_extent_t *taken, int count, int total);

/* The first extent with free sectors below it, which moving down would close; -1 when they lie
 * packed from the start. */
int app_space_to_move(const app_space_extent_t *taken, int count);

/* Files: what is kept free for the applications that write */

/* What the applications' file system needs free to work in. */
#define APP_SPACE_FILES_SPARE_BYTES (13 * 4096)

typedef struct {
    bool writes_files; /* it has HOST_FILES_WRITER_MAX */
    long files_bytes;  /* what its data files take now, in whole blocks */
} app_space_files_t;

/* What has to stay free for them: for each one that writes, the rest of its HOST_FILES_WRITER_MAX. */
long app_space_promised(const app_space_files_t *apps, int count);

#ifdef __cplusplus
}
#endif

/* What a stored value takes of the application store's partition: two entries for any, and
 * one for every 32 bytes of it. Counted so, not by the value's length, or many small keys fill
 * the partition all applications share while each is far under its share. The device (app_kv.c)
 * and the simulator count the same way. */
#define APP_SPACE_KV_ENTRY_BYTES 32

static inline size_t app_space_kv_bytes(size_t value_length)
{
    return (2 + (value_length + APP_SPACE_KV_ENTRY_BYTES - 1) / APP_SPACE_KV_ENTRY_BYTES) *
           APP_SPACE_KV_ENTRY_BYTES;
}
