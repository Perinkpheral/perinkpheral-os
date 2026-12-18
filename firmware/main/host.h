/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include "app_delivery.h"
#include "launcher.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The main event loop: takes events off the queue one at a time, lets the window
 * manager and the scene on the screen react, and offers the frame to the display
 * when it changed. Never returns. */
void host_run(void) __attribute__((noreturn));

/* The deadlines of the whole host are kept from here on, and those that come are
 * answered by the main event loop. Before anything that has one. */
void host_deadlines_start(void);

/* Restarts the device, or resets it to factory state, about a second from now, so
 * that the response to the requester is sent first. The stop runs on the main event
 * loop and notifies the loaded application first. From any task. */
typedef enum {
    HOST_STOP_RESTART,
    HOST_STOP_FACTORY_RESET, /* the settings and what applications stored are erased on the way up */
} host_stop_t;
void host_stop_soon(host_stop_t why);

/* Redraws the screen and shows it now, after a change that affects every frame:
 * with a full refresh when is_clean (the typeface or the language changed), else a
 * partial one. Main event loop only. */
void host_redraw(bool is_clean);

/* What an application keeps on a side of the header (0 left, 1 right) while it is
 * away: an icon of the host's set (or -1) and a line. Both empty: the side is free
 * again. Main event loop only. */
void host_set_header_status(uint32_t app_id, int side, int icon, const char *text);

/* Queues an application's notification. It is shown over the current scene after the
 * calling handler returns and stays until the user dismisses it; several are shown in
 * turn. Main event loop only. False: the queue is full. */
bool host_notify(const char *first, const char *second, const char *detail, int icon);

/* Confirms an irreversible network request on the device: the device shows the
 * question (two lines, an icon beside them (a gfx_icon_id_t), and the OK action) and
 * this waits up to a minute for a press. From any task but the main event loop. One
 * question at a time: a second one meanwhile returns HOST_ANSWER_BUSY at once. */
typedef enum {
    HOST_ANSWER_CONFIRMED,
    HOST_ANSWER_NOT_CONFIRMED,
    HOST_ANSWER_BUSY,
} host_answer_t;

host_answer_t host_confirm_on_device(const char *first, const char *second, int icon, const char *action);

/* The device is busy with something that takes a while and must not be interrupted:
 * the screen says so, in two lines, until host_work_is_over() or until the device
 * restarts, when the work was an update. From any task but the main event loop. */
void host_show_working(const char *first, const char *second);
void host_work_is_over(void);

/* Only for code on the main event loop (a handler of events_call()).
 *
 * Reloads the list of installed applications after an install or a removal. */
void host_reload_apps(void);

/* As host_reload_apps() from inside an application's handler, where the list cannot
 * be reloaded at once because the application is one of its scenes: the reload runs
 * after the handler returns. Never dropped. */
void host_reload_apps_later(void);

/* Removes an installed application on a request from inside another application's
 * handler: after the handler returns, followed by a reload of the list. */
bool host_remove_app_later(const char *app_name);

/* The menu's order as the page asks it: the installed applications' names, each exactly
 * once, the system entries keeping their places. LAUNCHER_ORDER_MOVING while a row is
 * being moved in the device's menu: the request can wait and be made again. The menu's
 * selection stays on the same application, and the screen shows the new order when the
 * menu is the one shown. */
launcher_order_result_t host_set_menu_order(const char *const *names, int count);

/* The application the next start opens, before the default one: the development
 * tools' run. */
void host_start_once(const char *app_name);

/* Delivers to the application, on the screen or off it. Returns false when the
 * application is unknown or no instance accepts the rest of a piecewise answer. */
bool host_deliver(const char *app_name, const app_delivery_t *delivery);
/* Whether the last host_deliver() found no instance to take its delivery: none could be loaded, or
 * the one receiving the answer is gone. */
bool host_delivery_was_lost(void);

/* Takes the application off the screen and out of the stack and runs its last
 * handlers, before its files go: what it saves in app_on_terminate() is checked
 * against a manifest that is still there. Main event loop only. */
void host_close_app(const char *app_name);

/* For the development tools, on the main event loop: `scene` on the screen as if
 * chosen in the menu; how many times the panel was refreshed since start, which
 * distinguishes a new frame from one already seen; and whether a newer frame waits for
 * the panel. */
void host_open_from_menu(scene_t *scene);
/* After commit and installed callbacks; opens only a ready installed app. */
void     host_open_installed_app(const char *app_name);
uint32_t host_frames_shown(void);
bool     host_frame_is_pending(void);

#ifdef __cplusplus
}
#endif
