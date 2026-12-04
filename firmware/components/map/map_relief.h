/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdint.h>

/* row and column are the fixed-point arc-minute coordinates from map_pixel_cell(). */
int map_relief_shade(int32_t row, int32_t column, int land);
