/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Notices requested by applications, waiting their turn: the first is on the screen, the rest
 * follow, oldest first. A restart drops them. The host chooses the scene that shows one; the
 * queue says when. Pure, host-tested. */

#define NOTICE_QUEUE_MAX          4
#define NOTICE_QUEUE_LINE_BYTES   64 /* first and second, with the terminator; as in host_notice_t */
#define NOTICE_QUEUE_DETAIL_BYTES 96
#define NOTICE_QUEUE_SOURCE_BYTES 48 /* the posting application's title, as its manifest holds it */

typedef struct {
    char first[NOTICE_QUEUE_LINE_BYTES];
    char second[NOTICE_QUEUE_LINE_BYTES];
    char detail[NOTICE_QUEUE_DETAIL_BYTES];
    char source[NOTICE_QUEUE_SOURCE_BYTES]; /* who posted it; empty when unknown */
    int  timeout_s;                         /* on the screen this long, then dismissed; 0: until a press */
    int  icon;
} notice_entry_t;

typedef struct {
    notice_entry_t waiting[NOTICE_QUEUE_MAX]; /* the first is the one shown, when one is */
    int            count;
    bool           is_shown;
    bool           is_seen; /* dismissed: it leaves once the handler has returned */
} notice_queue_t;

void notice_queue_init(notice_queue_t *queue);

/* Appends a notice. A text that is too long is cut between characters; NULL is empty. `source`
 * is copied: the application may be removed while its notice waits. `timeout_s` counts from
 * the moment the notice is shown, not from this call. Returns false when the queue is full. */
bool notice_queue_add(notice_queue_t *queue, const char *first, const char *second, const char *detail,
                      int icon, const char *source, int timeout_s);

/* The user dismissed the shown notice. Call from inside its scene's handler. */
void notice_queue_dismiss(notice_queue_t *queue);

/* Call after the handler. Returns true when the shown notice was dismissed and has left the
 * queue: its scene is to be closed. */
bool notice_queue_take_dismissed(notice_queue_t *queue);

/* The shown notice left the screen another way (the long press that empties the stack): counts
 * as seen and leaves the queue. */
void notice_queue_gone(notice_queue_t *queue);

/* The next to show, now shown; NULL when one is shown already or none waits. */
const notice_entry_t *notice_queue_next(notice_queue_t *queue);

bool notice_queue_is_shown(const notice_queue_t *queue);

#ifdef __cplusplus
}
#endif
