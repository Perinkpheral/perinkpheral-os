/* SPDX-License-Identifier: MIT */
#include "map_relief.h"
#include "map_geo.h"
/* A presence bit represents four adjacent two-bit samples. The offset of each strip is
 * relative to the tile's first packet. Empty tiles all use entry zero. */
typedef struct {
    uint32_t present[8];
    uint8_t  strip_offset[8];
    uint32_t first_packet;
} relief_tile_t;
#include "map_relief_data.inc"

enum { TILE = 32, CELL = 8 << MAP_CELL_FRACTION_BITS };
_Static_assert(RELIEF_WIDTH * 8 == 21600 && RELIEF_HEIGHT * 8 == 10800, "relief covers the whole earth");
_Static_assert(sizeof(relief_tile_t) == 44, "size used by the relief generator");

static int tone(int x, int y)
{
    static const int8_t  offset[] = { 0, -3, 3, 8 };
    unsigned             id = relief_grid[(y / TILE) * ((RELIEF_WIDTH + TILE - 1) / TILE) + x / TILE];
    const relief_tile_t *tile = &relief_tiles[id];
    unsigned             strip = y % TILE / 4;
    uint32_t             bit = 1u << ((y % 4) * 8 + x % TILE / 4);
    uint32_t             mask = tile->present[strip];
    if (!(mask & bit)) {
        return 0;
    }
    unsigned packet = tile->first_packet + tile->strip_offset[strip] + __builtin_popcount(mask & (bit - 1));
    return offset[(relief_packets[packet] >> (2 * (x % 4))) & 3];
}

int map_relief_shade(int32_t row, int32_t column, int land)
{
    /* Samples are centred on cells. Longitude wraps at the date line, latitude ends at the poles. */
    int c = column - CELL / 2;
    if (c < 0) {
        c += RELIEF_WIDTH * CELL;
    }
    int r = row - CELL / 2;
    if (r < 0) {
        r = 0;
    }
    if (r > (RELIEF_HEIGHT - 1) * CELL) {
        r = (RELIEF_HEIGHT - 1) * CELL;
    }
    int x = c / CELL, y = r / CELL;
    int east = x + 1 == RELIEF_WIDTH ? 0 : x + 1;
    int south = y + 1 == RELIEF_HEIGHT ? y : y + 1;
    int fx = c % CELL * 16 / CELL, fy = r % CELL * 16 / CELL;
    int top = tone(x, y) * (16 - fx) + tone(east, y) * fx;
    int bottom = tone(x, south) * (16 - fx) + tone(east, south) * fx;
    int shade = (land * 256 + top * (16 - fy) + bottom * fy + 128) / 256;
    return shade < 0 ? 0 : shade > MAP_SHADE_MAX ? MAP_SHADE_MAX : shade;
}
