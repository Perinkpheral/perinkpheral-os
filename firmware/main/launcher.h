/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include "app_manifest.h"
#include "catalog.h"
#include "scenes.h"

#ifdef __cplusplus
extern "C" {
#endif

/* What the device can show: the installed applications, each as a scene, and the
 * host's own pages. */

/* The installed applications (from a catalog, or uploaded by a developer) and the
 * system ones. */
#define LAUNCHER_ENTRIES_MAX (CATALOG_INSTALLED_MAX + 3)

/* Reads the store and builds the scenes; once, at start. */
void launcher_start(void);

/* A file of a system application (its words in another language, part of the
 * firmware), or NULL. */
const uint8_t *launcher_system_file(const char *app_name, const char *file, size_t *size);

/* The store changed: rebuilds the scenes of the installed applications. `drop` is
 * called for every old scene before it is freed, so that holders of its pointer
 * release it; the system applications are unchanged. Main event loop only, with
 * nothing of the poller held: the departing applications run their last handlers,
 * and those may call the poller. */
typedef void (*launcher_drop_fn)(scene_t *scene, void *context);
void launcher_reload(launcher_drop_fn drop, void *context);

/* The About application, which the splash also shows; NULL when the firmware was
 * built without a valid one. */
scene_t *launcher_about(void);

/* The Setup application, shown when the device has no network; NULL as above. */
scene_t *launcher_setup(void);

/* Any scene by its application's name, a system one ("sys.about") included; for the
 * development tools. NULL when there is none. */
scene_t *launcher_scene(const char *name);

/* What the menu lists: applications by title, then the host's pages. */
menu_entry_t *launcher_entries(int *count);

/* Keeps the entries in the order the user set in the menu, for the next start. */
void launcher_save_order(const menu_entry_t *entries, int count);

/* What became of a request to reorder the menu. */
typedef enum {
    LAUNCHER_ORDER_KEPT,      /* the menu stands as asked; the order is kept */
    LAUNCHER_ORDER_NOT_A_SET, /* the names are not the installed applications */
    LAUNCHER_ORDER_NOT_SAVED, /* the set fits, but the order could not be kept */
    LAUNCHER_ORDER_MOVING,    /* a row is being moved in the device's menu: ask again later */
} launcher_order_result_t;

/* Puts the menu's installed applications in the order `names` lists them: the names
 * must be the installed applications, each exactly once; the system entries keep
 * their places. The menu then lists them so, and a restart reads the same order.
 * Main event loop only, which owns the menu's order; the menu stands as it was
 * unless LAUNCHER_ORDER_KEPT. */
launcher_order_result_t launcher_reorder_apps(const char *const *names, int count);

/* Removes an installed application: its files and its code and, with `forgets`, its
 * stored data, which otherwise stays for a reinstall. False when the files could not
 * be removed; nothing else is changed then. Main event loop only; the list must be
 * reloaded after it (host_reload_apps(), or host_reload_apps_later() from inside an
 * application's handler). */
bool launcher_remove(const char *app_name, bool forgets);

/* Maximum number of installed applications. */
#define LAUNCHER_INSTALLED_MAX (LAUNCHER_ENTRIES_MAX - 3)

/* Copies the current installed applications: for any task but the main event loop,
 * never blocks. A reader interrupted by a reload copies again. Returns how many;
 * `capacity` is at least LAUNCHER_INSTALLED_MAX. */
int launcher_read_installed(app_manifest_t *copy, int capacity);

/* The installed applications that can be started, as their manifests say. The list
 * itself: only for the main event loop, and for the poller while it is held. */
const app_manifest_t *launcher_installed(int *count);

/* One of them, by its name or by its id; NULL when it is not installed. As the
 * list: the main event loop's. */
const app_manifest_t *launcher_find(const char *app_name);
const app_manifest_t *launcher_find_id(uint32_t app_id);

/* The staged package must not share another installed application's id. Main event
 * loop only, before committing its files. */
bool launcher_incoming_id_is_unique(const char *app_name, const char *manifest);

/* The scene of an installed application; NULL when there is none by that name. */
scene_t *launcher_app_scene(const char *app_name);

/* The name of the application this scene is; NULL for the host's own. */
const char *launcher_app_name(const scene_t *scene);

#ifdef __cplusplus
}
#endif
