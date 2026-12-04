/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>

enum { MAP_RIVER, MAP_LAKE, MAP_ISLAND };
enum { MAP_WATER_MAX_POINTS = 512 };

/* Coordinates and bounds are in hundredths of a degree. Each path starts
 * relative to (west, south). An island directly follows its lake. */
typedef struct {
    uint32_t offset;
    int16_t west, south, east, north;
    uint16_t count;
    uint8_t kind, rank;
} map_water_path_t;

extern const unsigned map_water_path_count;
extern const map_water_path_t map_water_paths[];
extern const uint8_t map_water_coordinates[];
