/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "json_pick.h"
#include "scene.h"
#include "wm.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Delivers an answer from the network to its application, on the screen or not. An application on
 * the screen receives the call directly. Memory holds one application, so for one off the screen
 * the current scene is suspended, the owner is loaded for the delivery and unloaded after it, and
 * the scene is resumed, unless the owner requested the screen and received it. The frame is not
 * touched in between. Pure; host-tested with a real module. */

/* An application that asked for the screen is not given it again sooner than this, so two
 * of them do not fight over it. A long press on BACK takes it from both. */
#define APP_FOCUS_MIN_GAP_MS 30000

struct host_answer_info; /* host_answer_info_t of host_api.h */

typedef enum {
    APP_DELIVERY_PIECE,       /* a piece of an answer as it came: app_on_data() */
    APP_DELIVERY_POLL_FAILED, /* a poll that could not start; policy comes from its loaded manifest */
    APP_DELIVERY_VALUES,      /* values picked out of an answer: app_on_picked() */
    APP_DELIVERY_REFRESH,     /* a refresh poll is due: app_on_data() with an empty whole answer */
    APP_DELIVERY_INTENT,      /* a subscribed intent: app_on_intent(); `request` is the intent */
    APP_DELIVERY_ALARM,       /* the alarm it set has come: app_on_alarm() */
    APP_DELIVERY_SETTINGS,    /* the user changed its settings: app_on_settings() */
    APP_DELIVERY_INSTALLED,   /* new on this device: app_on_installed() */
    APP_DELIVERY_UPDATED,     /* replaced another version of itself: app_on_updated() */
} app_delivery_kind_t;

typedef struct {
    /* After loading, before entering the handler (including a trapping handler). False defers
     * delivery: a durable consumption marker did not commit. */
    bool (*loaded)(void *context);
    void               *loaded_context;
    app_delivery_kind_t kind;
    int                 request;     /* the poll's number in the manifest; the alarm's for an alarm */
    int                 http_status; /* or, when the request failed, a HOST_FAILED_* */
    /* Delivered only to an application on the screen; never loads one. Used for a report with no
     * new data, such as a poll that could not start. */
    bool only_on_screen;
    /* PIECE: the failure that ends an answer whose rest no instance took. Delivered only to the
     * instance receiving that answer; never loads one. */
    bool is_closing;
    /* PIECE: inspect headers before reading the body; never a raw callback. */
    bool headers_only;
    /* PIECE and VALUES: what else is known of the answer, or NULL. */
    const struct host_answer_info *response;
    const struct answer_headers   *headers; /* borrowed, never retained after the handler */
    /* PIECE and VALUES of a poll with "each": the item of the list it went over. Without has_item,
     * none. */
    bool has_item;
    int  item;
    /* PIECE */
    const uint8_t *data;
    size_t         length;
    int            flags; /* HOST_DATA_* */
    /* VALUES: what was picked out of the answer, or NULL. */
    json_pick_t *picked;
} app_delivery_t;

/* How long after its settings were saved an application on the screen is shown at once whatever
 * arrives for it. */
#define APP_SETTINGS_SHOWN_SOON_MS (30 * 1000)

/* How long after a user press an application in the background does not take the screen: the
 * user is reading or setting something, and screen_request() would take it from under their
 * hands. A notification_post() cannot wait. */
#define APP_FOCUS_AFTER_PRESS_MS (30 * 1000)

typedef struct {
    scene_t *in_background;   /* owner loaded off the screen, between its first piece and its last */
    bool     is_mid_answer;   /* pieces of an answer are still to come for it */
    scene_t *answer_owner;    /* the stream's receiver, on or off the screen */
    uint64_t answer_instance; /* 0 once interrupted; remaining pieces are dropped */
    int      answer_request;  /* the number that answer is delivered under */
    bool     has_given_focus;
    int64_t  last_focus_ms;
    int64_t  last_press_ms; /* the user's last press: 0 for none yet */
    /* Whose settings were saved last, and when: only compared. */
    const scene_t *settings_owner;
    int64_t        settings_ms;
} app_delivery_state_t;

void app_delivery_init(app_delivery_state_t *state);

/* The user pressed something while an application takes an answer off the screen piece by
 * piece: it is unloaded and the scene comes back to take the press. The rest of the answer is
 * dropped, and `abandoned` says whose answer that was so the asker can ask again; its `owner`
 * is NULL when no answer was being taken. */
typedef struct {
    scene_t *owner;
    int      request;
    /* app_deliver() of a piece that is not the last: no instance takes the rest of this answer. The
     * instance that received its first piece is unloaded or stopped, or no longer reads pieces or a
     * document. */
    bool rest_unwanted;
    /* No instance took this delivery: none could be loaded, or the one receiving the answer is
     * gone. False for a delivery meant only for the screen. */
    bool lost;
} app_abandoned_t;

/* A user press at `now_ms`. */
void app_delivery_record_press(app_delivery_state_t *state, int64_t now_ms);

/* Aborts background delivery for a press; a foreground stream survives while its receiving
 * instance is loaded. Also reports a stream whose instance was already unloaded by navigation. */
void app_delivery_abort(app_delivery_state_t *state, wm_t *wm, int64_t now_ms, app_abandoned_t *abandoned);

/* `owner` is the scene of the application the answer is for. Returns an interrupted stream once, so
 * the caller can reschedule its poll. */
app_abandoned_t app_deliver(app_delivery_state_t *state, wm_t *wm, scene_t *owner,
                            const app_delivery_t *delivery, int64_t now_ms);

#ifdef __cplusplus
}
#endif
