/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * Helpers for null-terminated strings. Perinkpheral OS calls take a pointer
 * and a length; these take a string. Drawing helpers require app_on_draw();
 * app_text_width() and app_text_center_x() work in any handler.
 */
#pragma once

#include <stdint.h>

#include "host_api.h"

/* Width of `text` in `font` (HOST_FONT_*), in pixels. */
int32_t app_text_width(int32_t font, const char *text);

/* Draws `text` with its left edge at `x` and the top of its line at `y`.
 * Returns the width drawn. */
int32_t app_draw_text(int32_t x, int32_t y, int32_t font, const char *text);

/* Returns the x at which `text` starts so that its ink is centred on the
 * column `center`. A text with no ink is centred by its advance width. Uses
 * gfx_text_ink(). */
int32_t app_text_center_x(int32_t center, int32_t font, const char *text);

/* Draws `text` centred on the column `center`, by its ink. */
void app_draw_centered(int32_t center, int32_t y, int32_t font, const char *text);

/* Draws `text` with its right edge at `right`. */
void app_draw_right(int32_t right, int32_t y, int32_t font, const char *text);

/* Draws the action row along the bottom: the labels of OK and BACK. NULL or ""
 * is no button. */
void app_draw_actions(const char *ok, const char *back);

/* Draws cells in one common size: the largest size at which the longest value
 * fits (ui_cell_fit). Sets `size` of every cell. `pictures` and `icons` may
 * be NULL; otherwise one entry per cell, 0 and HOST_ICON_NONE for a cell
 * without. Cell contents and positions are set by the application. */
void app_draw_cells(host_cell_t *cells, const uint8_t *const *pictures, const int32_t *icons, int32_t count);
