/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "notifications.h"

#include <stddef.h>

#include "host_api.h"
#include "notice_queue.h"
#include "scenes.h"

/* The queue stores a notification's texts at their full contract length. */
_Static_assert(NOTICE_QUEUE_LINE_BYTES == sizeof(((host_notice_t *)0)->first) &&
                   NOTICE_QUEUE_LINE_BYTES == sizeof(((host_notice_t *)0)->second) &&
                   NOTICE_QUEUE_DETAIL_BYTES == sizeof(((host_notice_t *)0)->detail),
               "a notice waits as the contract has it");

#define RETRY_MS 1000

static notifications_host_t s_host;
static notice_queue_t       s_queue;
static scene_t             *s_scene;

/* While a long BACK takes the screen home: the scenes leaving it run their last handlers. */
static bool s_is_going_home;
/* The user left a notification with the long press that empties the stack, or one was posted
 * on the way: they want the menu, and the notifications that wait are shown at their next
 * press, not over it at once. */
static bool s_is_held_by_user;

void notifications_start(const notifications_host_t *host)
{
    s_host = *host;
    s_scene = NULL;
    s_is_going_home = false;
    s_is_held_by_user = false;
    notice_queue_init(&s_queue);
}

bool notifications_post(const char *first, const char *second, const char *detail, int icon,
                        const char *source, int timeout_s)
{
    bool is_added = notice_queue_add(&s_queue, first, second, detail, icon, source, timeout_s);
    if (is_added && s_is_going_home) {
        s_is_held_by_user = true; /* not over the menu the user asked for */
    }
    return is_added;
}

static void on_dismissed(void)
{
    s_host.cancel_deadline();
    notice_queue_dismiss(&s_queue);
}

/* A press that came first cancelled the deadline; one that comes with it finds the
 * notification dismissed already. */
void notifications_time_out(void)
{
    if (!notice_queue_is_shown(&s_queue)) {
        return;
    }
    if (s_host.is_delivering()) {
        /* Its scene is set aside for an answer in pieces: closed when the screen is back. */
        s_host.set_deadline(RETRY_MS);
        return;
    }
    notice_queue_dismiss(&s_queue);
}

void notifications_record_press(void)
{
    s_is_held_by_user = false;
}

void notifications_record_going_home(bool is_going)
{
    s_is_going_home = is_going;
}

static const char *line_or_none(const char *text)
{
    return text[0] != '\0' ? text : NULL;
}

void notifications_after_event(void)
{
    if (notice_queue_take_dismissed(&s_queue)) {
        wm_close(s_host.wm, s_scene);
    }
    /* The user's long press that empties the stack took it off the screen: seen. */
    if (notice_queue_is_shown(&s_queue) && !wm_has(s_host.wm, s_scene)) {
        notice_queue_gone(&s_queue);
        s_host.cancel_deadline();
        s_is_held_by_user = true;
    }
    if (s_host.is_delivering() || s_is_held_by_user) {
        return;
    }
    const notice_entry_t *entry = notice_queue_next(&s_queue);
    if (entry != NULL) {
        s_scene = scene_notify(line_or_none(entry->first), line_or_none(entry->second),
                               line_or_none(entry->detail), entry->icon, line_or_none(entry->source),
                               on_dismissed);
        wm_open(s_host.wm, s_scene);
        wm_invalidate(s_host.wm, WM_CHANGED_URGENTLY);
        /* Counted from the showing: a notification that waited its turn has its whole time.
         * Without the deadline it stays until a press. */
        if (entry->timeout_s > 0) {
            s_host.set_deadline((int64_t)entry->timeout_s * 1000);
        }
    }
}
