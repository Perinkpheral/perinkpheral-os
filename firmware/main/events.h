/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The host's one queue. Every event - a press, a timer, a request of another task -
 * is posted from its own task and taken off by the main event loop one at a time,
 * so nothing in the host runs concurrently with anything else. */
typedef enum {
    EVENT_BUTTON,
    EVENT_DEADLINES,      /* some deadlines have come: see deadlines.h */
    EVENT_STATUS_CHANGED, /* what the header shows is different now */
    EVENT_STATUS_SET,     /* the same after a manual change (clock set by hand): redrawn at once */
    EVENT_CALL,           /* another task asks the main event loop to do something, and waits */
    EVENT_INTENT,         /* an intent for the subscribed applications */
} event_kind_t;

/* What a button did. A press arrives as it happens (down, up) and as what it
 * meant (short, long). */
typedef enum {
    EVENT_PRESS_DOWN,
    EVENT_PRESS_UP,
    EVENT_PRESS_SHORT,
    EVENT_PRESS_LONG,
} event_press_t;

typedef struct {
    event_kind_t kind;
    union {
        struct {
            uint8_t       index;     /* 0..3, as the buttons sit on the device */
            bool          long_held; /* release after LONG, even if LONG did not fit the queue */
            event_press_t press;
            int64_t       at_ms; /* uptime clock, ms */
        } button;                /* EVENT_BUTTON */
        void *call;              /* EVENT_CALL: of events_call() */
        int   intent;            /* EVENT_INTENT: a HOST_INTENT_* */
    };
} event_t;

void events_start(void);

/* From any task; never blocks. False: the queue is full and the event is lost. */
bool events_post(const event_t *event);

void events_post_button(uint8_t index, event_press_t press);

/* The main event loop owns the state; other tasks change it through this call.
 * `run` is called on the main event loop with `argument`, and this returns after
 * `run` returns; called from the main event loop itself, it runs `run` directly.
 * False, with nothing done, when the queue is full. */
typedef void (*events_call_fn)(void *argument);
bool events_call(events_call_fn run, void *argument);

/* As events_call() for a caller that can wait for space in the queue: returns after
 * `run` returns. Not for callers that must respond promptly. */
void events_call_blocking(events_call_fn run, void *argument);

/* For the main event loop: marks the calling task as it, and answers calls. */
void events_set_host_loop_task(void);
void events_answer_call(void *call);

/* Whether the caller is the main event loop: for code that waits for it and so must
 * never run on it. */
bool events_is_host_loop(void);

/* Posts an intent (a HOST_INTENT_*) for the subscribed applications. Safe from any
 * task; false when the queue is full. */
bool events_post_intent(int intent);

/* Blocks up to timeout_ms (UINT32_MAX: forever; 0: returns at once). */
bool events_wait(event_t *event, uint32_t timeout_ms);

/* Whether anything is in the queue now. */
bool events_are_waiting(void);

/* Logs how many events did not fit since the last report; for the main event loop. */
void events_report_dropped(void);

#ifdef __cplusplus
}
#endif
