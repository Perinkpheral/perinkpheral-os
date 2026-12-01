/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The glyph packs on the device: letters beyond ASCII for its fonts (see gfx.h), in
 * a partition of their own, used in place. A pack is whole sectors; several packs
 * stand side by side. The user adds and removes them from the page. */

#define GLYPHS_PACKS_MAX        8
#define GLYPHS_PACK_MAX_BYTES   (32 * 1024)
#define GLYPHS_SECTOR_BYTES     4096
/* Two sectors remain in memory while packs move past one another. */
#define GLYPHS_COMPACTION_BYTES (2 * GLYPHS_SECTOR_BYTES)

typedef struct {
    char   name[GFX_PACK_NAME_MAX + 1];
    size_t bytes;
} glyphs_pack_t;

/* Maps the partition and registers every pack in it with the fonts. Once, before anything
 * is drawn. A device without the partition has no packs. */
void glyphs_start(void);

/* Fills `packs` and returns how many there are. Safe from any task. */
int glyphs_list(glyphs_pack_t packs[GLYPHS_PACKS_MAX]);

/* Free space in bytes, a multiple of the sector size. */
size_t glyphs_free_bytes(void);

/* Installs a pack, replacing one of the same name. `pack` is the whole pack in
 * memory at an address that is a multiple of 4. Main event loop only: it owns the
 * fonts. False: not a valid pack, or no space. */
bool glyphs_install(const uint8_t *pack, size_t size);

/* Removes a pack; false when there is none of the name. Main event loop only. */
bool glyphs_remove(const char *name);

#ifdef __cplusplus
}
#endif
