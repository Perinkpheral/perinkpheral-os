/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app_delivery.h"
#include "gfx.h"
#include "header.h"
#include "scene.h"
#include "wm.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Shared only by the parts of the main event loop: host.c (loop, frame, buttons,
 * deadlines, stopping), host_notices.c (question, notices, work notice) and
 * host_apps.c (application list, deliveries, intents, the header's status). All of it
 * runs on the main event loop. */

/* What is on the screen, and whose answer is being taken off it. */
extern wm_t                 host_wm;
extern app_delivery_state_t host_delivery;

/* ---- host.c ---- */

/* Ends a background delivery in progress: the rest of the answer is dropped and its
 * poll asked again. */
void host_end_background_answer(void);

/* The scene whose picture the panel shows; read from other tasks too. */
const scene_t *host_scene_on_panel(void);

/* Rebuilds the menu and the splash for the current list of applications. */
void host_renew_menu(void);

/* ---- host_notices.c ---- */

void host_notices_start(void);
/* After every event: an answered question and a dismissed notice leave, and the next
 * notice is shown. Never from inside a scene's handler. */
void host_notices_after_event(void);
/* A press of the user's: notices held back since their long BACK may show again. */
void host_notices_record_press(void);
/* Around the long BACK that takes the screen home: a notice posted on the way, by
 * app_on_blur or app_on_terminate, shows at the next press. */
void host_notices_record_going_home(bool is_going);
void host_confirm_timed_out(void);
/* The shown notification's timeout passed: it is dismissed as by a press. */
void host_notice_timed_out(void);

/* ---- host_apps.c ---- */

/* True while an answer is delivered to an application that is not on the screen. */
bool host_is_delivering(void);
/* What applications keep in the header while off the screen. */
const header_state_t *host_header_state(void);
/* Delivers a due alarm to its application. */
void host_ring_alarm(uint32_t app_id, int alarm_number);
/* Delivers a HOST_INTENT_* to the subscribed applications. */
void host_notify_intent(int intent);
/* After every event: reloads the list if a handler requested it. */
void host_apps_after_event(void);

/* A text into a field of the host's: as much of it as fits, cut between characters,
 * never inside one. */
#define HOST_COPY_TEXT(field, text) gfx_text_copy((field), sizeof(field), (text))

#ifdef __cplusplus
}
#endif
