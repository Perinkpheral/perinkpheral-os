/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "scene.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The host's own scenes. Each ties a model to a view and decides what the buttons do;
 * none draws or knows about the panel. */

typedef struct {
    const char     *title;
    const uint16_t *icon; /* APP_ICON_CELLS rows, or NULL: see app_manifest.h */
    scene_t        *scene;
    const char     *name; /* the application's, "sys.settings" for a system one: what its place is kept by */
} menu_entry_t;

/* `entries` must outlive the scene. The user reorders them: a long OK press picks the
 * row, UP and DOWN move it, OK keeps the order, BACK restores it. */
scene_t *scene_menu(menu_entry_t *entries, int count);

/* Called with the entries in the order the user kept. */
typedef void (*scene_menu_order_fn)(const menu_entry_t *entries, int count);
void scene_menu_set_on_order(scene_menu_order_fn on_order);
/* Sets what BACK in the menu opens (the default application), or NULL for nothing. */
void scene_menu_set_back_target(scene_t *back_target);

/* The name of the row the selection stands on, or NULL when the menu lists no row. */
const char *scene_menu_selected_name(void);
/* True while a row is being moved: a long OK picked it up and it is not kept or put back. */
bool scene_menu_moving(void);
/* The entries were reordered under the scene and the new order is kept: the selection
 * stays on the row it named, a name the entries do not hold rests on the first row, and
 * nothing is moved. */
void scene_menu_entries_changed(const char *kept);

/* Returns the application `step` rows from `from` in menu order, wrapping at the ends
 * and skipping system pages; from a scene the menu does not list, the first one in that
 * direction. NULL when there is no other application. */
scene_t *scene_menu_neighbour(const scene_t *from, int step);

/* True when the menu has a row for `scene`: an application or a system page, not a notice. */
bool scene_menu_lists(const scene_t *scene);

/* Sets a timer for a scene; 0 ms cancels. */
typedef void (*scenes_set_timer_fn)(int id, int32_t milliseconds);

/* True when a scene held by another has a picture to draw now. */
typedef bool (*scenes_is_shown_fn)(scene_t *scene);

/* The power-up splash: gives the screen to `next` after a few seconds or on a press. It
 * shows `picture`, a full-screen scene (the About application); when `picture_is_shown`
 * says it cannot draw, the splash is skipped. */
scene_t *scene_boot_splash(scene_t *next, scenes_set_timer_fn set_timer, scene_t *picture,
                           scenes_is_shown_fn picture_is_shown);

/* Action the host performs when the user chooses it. */
typedef void (*scenes_action_fn)(void);

/* The applications partition cannot be read: offers to format it. BACK gives the screen
 * to `next`; OK calls `format`, which does not return the screen. */
scene_t *scene_storage_error(scene_t *next, scenes_action_fn format);

typedef void (*scenes_answer_fn)(bool is_confirmed);

/* A full-screen question from the network that only a person at the device may answer:
 * two lines ("Update", "firmware?"), an icon (a gfx_icon_id_t, or NOTICE_NO_ICON) and
 * the button labels; OK is `action`, BACK is Cancel. `answer` is called with the
 * choice, and with false whenever the scene loses the screen; the first call is the
 * answer. The texts must outlive the scene's time on the screen. */
scene_t *scene_confirm(const char *first, const char *second, int icon, const char *action,
                       scenes_answer_fn answer);

/* A notice from an application, under the header: up to two large lines, a line of
 * ordinary text, an icon. `source`, the application's title, stands in the header's left
 * side: "12:45, Amazon Leo" alone does not say which application speaks. OK and BACK both
 * dismiss it, once. The texts must outlive the scene's time on the screen; an empty one is
 * NULL. */
scene_t *scene_notify(const char *first, const char *second, const char *detail, int icon, const char *source,
                      scenes_action_fn seen);

/* A long operation such as a write of an update: two lines and three strokes under them.
 * The buttons do nothing. */
scene_t *scene_working(const char *first, const char *second);

#ifdef __cplusplus
}
#endif
