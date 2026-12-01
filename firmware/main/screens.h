/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The host's views: each turns a small struct into pixels on the given surface and lays
 * out against that surface's size, so a view works on the whole screen and under the
 * header. Views are pure: tools/preview renders them without the device. */

/* The host's header: icon and text on the left, text and icon on the right, a rule along
 * the bottom edge. A text that does not fit is cut with "..."; the two never meet. */
#define SCREENS_NO_ICON (-1)
typedef struct {
    int         left_icon;  /* a gfx_icon_id_t, or SCREENS_NO_ICON */
    const char *left;       /* NULL: nothing */
    const char *right;      /* "Wed 11 Nov"; NULL: nothing */
    int         right_icon; /* a gfx_icon_id_t, or SCREENS_NO_ICON */
} screens_header_t;

void screens_header(gfx_t *g, const screens_header_t *header);

/* The view requests only the rows it draws, so a list can have any length and live
 * anywhere. */
#define SCREENS_ICON_CELLS 11

typedef struct {
    const char     *title;
    const uint16_t *icon; /* SCREENS_ICON_CELLS rows, the leftmost cell the highest of
                             that many bits; NULL: a row without an icon */
} screens_menu_row_t;

typedef void (*screens_menu_row_fn)(void *context, int index, screens_menu_row_t *row);

/* Position of the menu's list: `first` is its top row, kept by the scene so rows move
 * only when the selection reaches an edge; `visible` is the number of rows shown, for
 * paging. */
typedef struct {
    int first;
    int visible;
} screens_menu_view_t;

/* A list of titles with optional icons; the selected row is white on a black bar. It
 * scrolls when longer than the surface. `is_moving`: the selected row is being moved;
 * it is framed, with UP and DOWN at the sides and OK in the middle along the bottom. */
void screens_menu(gfx_t *g, screens_menu_row_fn row_at, void *context, int count, int selected,
                  bool is_moving, screens_menu_view_t *view);

#ifdef __cplusplus
}
#endif
