/* SPDX-License-Identifier: MIT */
#pragma once
#include "map.h"

/* The second pass of map_draw reuses the coastal raster decoder's scratch. */
void map_draw_water(gfx_t *g, const map_view_t *view, int land, int sea, void *scratch);
