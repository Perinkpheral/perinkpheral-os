/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "screens.h"

#include <stddef.h>
#include <stdio.h>

#include "gfx_icons.h"
#include "kit.h"
#include "list.h"
#include "wm.h"

/* Host screens are black ink on white, no frame. The logo word uses the square font,
 * everything else Departure Mono. */

#define MARGIN 16

/* The connection icon: up to three bars growing to the right on an 11 x 11 canvas of 2 px
 * cells. */
#define ICON_CELL          2
#define HEADER_BASELINE    30
#define HEADER_ICON_GAP    12 /* icon to adjacent text */
#define HEADER_TEXTS_GAP   14 /* minimum between the two texts: one character */
#define HEADER_TEXT_BUFFER 96

/* The icon whose ink places `icon`: the connection icon with fewer bars stands where the
 * full one does, and does not move up and down as the signal changes. */
static int placed_as(int icon)
{
    return icon == GFX_ICON_SIGNAL_LOW || icon == GFX_ICON_SIGNAL_MEDIUM ? GFX_ICON_SIGNAL : icon;
}

/* Draws a header icon positioned by its ink, not its canvas: the ink starts (or, with
 * `from_right`, ends) at `edge` and is centred on the capitals' height. Returns the ink
 * width. */
static int header_icon(gfx_t *g, int icon, int edge, bool from_right)
{
    gfx_icon_ink_t ink;
    if (!gfx_icon_ink((gfx_icon_id_t)placed_as(icon), ICON_CELL, &ink)) {
        return 0;
    }
    int width = ink.last_x - ink.first_x + 1;
    int height = ink.last_y - ink.first_y + 1;
    int cap = gfx_font_cap_height(gfx_font_system());
    int ink_left = from_right ? edge - width : edge;
    int ink_top = HEADER_BASELINE - cap / 2 - height / 2;
    gfx_draw_icon(g, (gfx_icon_id_t)icon, ink_left - ink.first_x, ink_top - ink.first_y, ICON_CELL, true);
    return width;
}

void screens_header(gfx_t *g, const screens_header_t *header)
{
    const gfx_font_t *font = gfx_font_system();
    int               text_left = MARGIN, text_right = g->w - MARGIN;
    if (header->left_icon != SCREENS_NO_ICON) {
        text_left += header_icon(g, header->left_icon, MARGIN, false) + HEADER_ICON_GAP;
    }
    if (header->right_icon != SCREENS_NO_ICON) {
        text_right -= header_icon(g, header->right_icon, g->w - MARGIN, true) + HEADER_ICON_GAP;
    }

    const char *left = header->left != NULL ? header->left : "";
    const char *right = header->right != NULL ? header->right : "";
    int         available = text_right - text_left - HEADER_TEXTS_GAP;
    int         left_max, right_max;
    wm_header_share(gfx_text_font_width(font, left), gfx_text_font_width(font, right), available, &left_max,
                    &right_max);
    char fitted[HEADER_TEXT_BUFFER];
    gfx_fit_text(font, left, left_max, fitted, sizeof fitted);
    gfx_text_font(g, text_left, HEADER_BASELINE, font, fitted, true);
    gfx_fit_text(font, right, right_max, fitted, sizeof fitted);
    gfx_text_font(g, text_right - gfx_text_font_width(font, fitted), HEADER_BASELINE, font, fitted, true);
    gfx_fill(g, 0, g->h - 1, g->w, 1, true);
}

void screens_menu(gfx_t *g, screens_menu_row_fn row_at, void *context, int count, int selected,
                  bool is_moving, screens_menu_view_t *view)
{
    /* While moving a row the bottom is left for the button row. */
    const list_t list = { .count = count,
                          .selected = selected,
                          .is_framed = is_moving,
                          .height = is_moving ? g->h - KIT_ACTIONS_HEIGHT : 0,
                          .first = view != NULL ? view->first : 0 };
    int          first = list_first_row(g, &list);
    if (view != NULL) {
        view->first = first;
        view->visible = list_visible_rows(g, &list);
    }
    list_draw_scrollbar(g, &list);
    for (int index = first; index < first + list_visible_rows(g, &list) && index < count; index++) {
        screens_menu_row_t item;
        row_at(context, index, &item);
        /* Titles share one column whether or not a row has an icon. */
        list_row_t row = { .label = item.title, .icon = LIST_NO_ICON, .picture = item.icon };
        list_draw_row(g, &list, index, &row, true);
    }
    /* Moving: OK (keep the order) in the middle, the move keys at the sides, no words. */
    if (is_moving) {
        kit_actions(g, "", NULL);
        int baseline = kit_actions_baseline(g);
        kit_button(g, KIT_ACTIONS_MARGIN, baseline, "UP", NULL, false);
        kit_button(g, g->w - KIT_ACTIONS_MARGIN - kit_button_width("DOWN", NULL), baseline, "DOWN", NULL,
                   false);
    }
}
