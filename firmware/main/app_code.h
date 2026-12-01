/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Code of installed applications: a read-only mapped partition holding one module
 * per extent of whole sectors, each after a header that names its application. A
 * module runs from the mapping and is never copied into RAM, like the system
 * applications. Perinkpheral OS writes a module on install and erases it on removal;
 * nothing else writes the partition. Manifest, files and store stay in the
 * application's folder. A header without a valid size/name check is not accepted. */
#define APP_CODE_HEADER_BYTES 32 /* the mark, the module's size and name */

/* Called once before any query. Without the partition nothing is found and
 * applications run from their files. */
void app_code_start(void);

/* Returns the mapped module of the application, or NULL when it has none, its
 * package is incomplete or its newer file is unadopted. The pointer is valid until
 * the application list is reloaded; app_code_adopt() may move the module. */
const uint8_t *app_code_find(const char *apps_root, const char *app_name, size_t *size);

/* Whether a module of module_bytes fits, counting the sectors of the application's
 * current module as free: in one run or after compaction. Scans headers on the main
 * event loop; returns false when the main event loop refuses the query. */
bool app_code_has_space(const char *app_name, size_t module_bytes);

/* Bytes of the partition not taken by modules, or 0 when the main event loop
 * cannot take the query. */
size_t app_code_free_bytes(void);

/* Moves module files in the application folders (installation, upload, firmware
 * image) into the partition and removes the files. A module without space stays a
 * file. Compacts when the free space is fragmented. Main event loop only, with no
 * application loaded: erases and writes flash and moves code. */
void app_code_adopt(const char *apps_root);

/* Erases every module (the applications partition was formatted). A single module
 * is erased at the next app_code_adopt() after its application folder is removed,
 * never while an instance may still run from it. */
void app_code_erase_all(void);

#ifdef __cplusplus
}
#endif
