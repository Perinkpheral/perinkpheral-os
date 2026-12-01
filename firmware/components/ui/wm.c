/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "wm.h"

#include <assert.h>
#include <stddef.h>

/* A stronger reason is never replaced by a weaker one: a switch still waiting for the panel
 * stays a switch after one more key press. */
static void mark_changed(wm_t *wm, wm_change_t change)
{
    if (change == WM_CHANGED_CLEANLY || change == WM_CHANGED_IN_A_ROW || change == WM_CHANGED_URGENTLY) {
        if (change > wm->redraw_policy) {
            wm->redraw_policy = change;
        }
    } else if (change > wm->change) {
        wm->change = change;
    }
}

static void switch_to_scene(wm_t *wm, scene_t *next)
{
    /* The scene already there stays, unless it was suspended: then it enters again. */
    if (next == NULL || (next == wm->current && !wm->suspended)) {
        return;
    }
    if (wm->before_switch != NULL) {
        wm->before_switch(wm->before_switch_context);
        /* The callback may have resumed the suspended scene itself. */
        if (next == wm->current && !wm->suspended) {
            return;
        }
    }
    /* A suspended scene has already left, unless it stays through a suspension. One that
     * stays and is given the screen again never left it. */
    bool has_left = wm->suspended && !wm->current->stays_through_suspend;
    bool never_left = wm->suspended && next == wm->current && !has_left;
    if (wm->current != NULL && !has_left && !never_left && wm->current->ops->leave != NULL) {
        wm->current->ops->leave(wm->current);
    }
    wm->suspended = false;
    wm->current = next;
    if (!never_left && next->ops->enter != NULL) {
        next->ops->enter(next);
    }
    mark_changed(wm, WM_CHANGED_BY_SWITCH);
}

static scene_t *top(const wm_t *wm)
{
    return wm->depth > 0 ? wm->stack[wm->depth - 1] : wm->home;
}

static int index_of(const wm_t *wm, const scene_t *scene)
{
    for (int i = 0; i < wm->depth; i++) {
        if (wm->stack[i] == scene) {
            return i;
        }
    }
    return -1;
}

static int index_of(const wm_t *wm, const scene_t *scene);

static void discard(scene_t *scene)
{
    if (scene != NULL && scene->ops->discard != NULL) {
        scene->ops->discard(scene);
    }
}

/* Records a scene removed from the stack. Its discard runs once the step is done: the switch may
 * first end a suspension (return the screen to a scene and take it again), and that blur must
 * not reach a discarded scene. */
static void drop(wm_t *wm, scene_t *scene)
{
    if (scene != NULL && wm->dropped_count < WM_STACK_DEPTH + 1) {
        wm->dropped[wm->dropped_count++] = scene;
    }
}

/* The step is done: scenes neither in the stack nor on the screen are gone. */
static void discard_dropped(wm_t *wm)
{
    for (int i = 0; i < wm->dropped_count; i++) {
        scene_t *scene = wm->dropped[i];
        if (scene != wm->current && index_of(wm, scene) < 0) {
            discard(scene);
        }
    }
    wm->dropped_count = 0;
}

/* The stack emptied: every scene in it is discarded. */
static void drop_all(wm_t *wm)
{
    for (int i = 0; i < wm->depth; i++) {
        drop(wm, wm->stack[i]);
    }
    wm->depth = 0;
}

static void remove_at(wm_t *wm, int place)
{
    for (int i = place; i + 1 < wm->depth; i++) {
        wm->stack[i] = wm->stack[i + 1];
        wm->beside[i] = wm->beside[i + 1];
    }
    wm->depth--;
}

/* The home is already under everything; at the bottom of the stack it would appear twice. */
static void settle(wm_t *wm)
{
    while (wm->depth > 0 && wm->stack[0] == wm->home) {
        remove_at(wm, 0);
    }
}

/* Pushes onto the top. A scene already in the stack is moved there; what was over it stays and
 * is what BACK returns to. */
static void push(wm_t *wm, scene_t *scene)
{
    int place = index_of(wm, scene);
    if (place >= 0) {
        remove_at(wm, place);
    } else if (wm->depth == WM_STACK_DEPTH) {
        drop(wm, wm->stack[0]);
        remove_at(wm, 0); /* the oldest is dropped */
    }
    wm->beside[wm->depth] = false;
    wm->stack[wm->depth++] = scene;
    settle(wm);
}

static void show_top(wm_t *wm)
{
    switch_to_scene(wm, top(wm));
}

static void open_over_current(wm_t *wm, scene_t *scene)
{
    if (scene == NULL) {
        discard_dropped(wm);
        return;
    }
    if (scene == wm->home) {
        /* The menu is the beginning: scenes open before are done with, and BACK there leads
         * nowhere. */
        drop_all(wm);
    } else {
        push(wm, scene);
    }
    show_top(wm);
    discard_dropped(wm);
}

/* Opened from the menu: a fresh start, whatever the menu was opened over. */
static void open_from(wm_t *wm, const scene_t *opener, scene_t *scene)
{
    if (opener == wm->home) {
        drop_all(wm);
        if (scene != wm->current) {
            discard(scene); /* fresh start even when it waited in the stack; not loaded now */
        }
    }
    open_over_current(wm, scene);
}

static void replace(wm_t *wm, const scene_t *done, scene_t *scene)
{
    int place = index_of(wm, done);
    if (place >= 0) {
        drop(wm, wm->stack[place]);
        remove_at(wm, place);
    }
    open_over_current(wm, scene);
}

static void go_back(wm_t *wm)
{
    if (wm->depth > 0) {
        /* One of a row of applications: the entry under it is its neighbour, not where it was
         * opened from, and BACK from an application is the menu. */
        bool was_beside = wm->beside[wm->depth - 1];
        drop(wm, wm->stack[--wm->depth]);
        if (was_beside) {
            drop_all(wm);
        }
        settle(wm);
    }
    show_top(wm);
    discard_dropped(wm);
}

void wm_init(wm_t *wm, scene_t *home, scene_t *first, wm_draw_header_fn draw_header, void *header_context)
{
    assert(home != NULL && first != NULL && draw_header != NULL);
    wm->home = home;
    wm->current = NULL;
    wm->depth = 0;
    wm->change = WM_CLEAN;
    wm->redraw_policy = WM_CLEAN;
    wm->suspended = false;
    wm->dropped_count = 0;
    wm->draw_header = draw_header;
    wm->header_context = header_context;
    wm->before_switch = NULL;
    wm->before_switch_context = NULL;
    open_over_current(wm, first);
}

void wm_before_switch(wm_t *wm, wm_before_switch_fn before, void *context)
{
    wm->before_switch = before;
    wm->before_switch_context = context;
}

/* `cause`: the reason for a redraw requested by this reaction. */
static void react(wm_t *wm, scene_reaction_t reaction, wm_change_t cause)
{
    switch (reaction.kind) {
    case SCENE_IGNORED:
        break;
    case SCENE_REDRAW:
        mark_changed(wm, cause);
        break;
    case SCENE_REDRAW_SOON:
        mark_changed(wm, WM_CHANGED_URGENTLY);
        mark_changed(wm, cause);
        break;
    case SCENE_REDRAW_NO_BLINK:
        /* Also under a finger: a press must not make the row blink. */
        mark_changed(wm, WM_CHANGED_IN_A_ROW);
        break;
    case SCENE_REDRAW_CLEAN:
        mark_changed(wm, WM_CHANGED_CLEANLY);
        break;
    case SCENE_OPEN:
        open_from(wm, wm->current, reaction.open);
        break;
    case SCENE_REPLACE:
        replace(wm, wm->current, reaction.open);
        break;
    case SCENE_BACK:
        go_back(wm);
        break;
    }
}

void wm_button(wm_t *wm, scene_button_t button, scene_press_t press)
{
    if (wm->suspended) {
        return;
    }
    /* The one press no scene can take away from the user. In the menu it is the menu's: it
     * starts what the menu is doing, a row being moved. */
    if (button == SCENE_BUTTON_BACK && press == SCENE_PRESS_LONG && wm->current != wm->home) {
        open_over_current(wm, wm->home);
        return;
    }

    react(wm, wm->current->ops->button(wm->current, button, press), WM_CHANGED_BY_INPUT);
}

void wm_timer(wm_t *wm, int timer_id)
{
    if (!wm->suspended && wm->current->ops->timer != NULL) {
        react(wm, wm->current->ops->timer(wm->current, timer_id), WM_CHANGED_BY_DATA);
    }
}

void wm_scene_reacted(wm_t *wm, const scene_t *scene, scene_reaction_t reaction, wm_change_t cause)
{
    if (!wm->suspended && scene == wm->current) {
        react(wm, reaction, cause);
    }
}

void wm_suspend(wm_t *wm)
{
    if (wm->suspended) {
        return;
    }
    if (!wm->current->stays_through_suspend && wm->current->ops->leave != NULL) {
        wm->current->ops->leave(wm->current);
    }
    wm->suspended = true;
}

void wm_resume(wm_t *wm)
{
    if (!wm->suspended) {
        return;
    }
    wm->suspended = false;
    if (!wm->current->stays_through_suspend && wm->current->ops->enter != NULL) {
        wm->current->ops->enter(wm->current);
    }
    /* The scene starts from what it stored; the frame may differ. */
    mark_changed(wm, WM_CHANGED_BY_DATA);
}

void wm_open(wm_t *wm, scene_t *scene)
{
    open_over_current(wm, scene);
}

void wm_open_from_home(wm_t *wm, scene_t *scene)
{
    open_from(wm, wm->home, scene);
}

void wm_open_beside(wm_t *wm, scene_t *scene)
{
    if (scene == NULL || scene == wm->home || wm->current == wm->home) {
        open_from(wm, wm->home, scene);
        return;
    }
    int place = index_of(wm, wm->current);
    if (place >= 0) {
        wm->beside[place] = true;
    }
    push(wm, scene);
    wm->beside[wm->depth - 1] = true;
    show_top(wm);
    discard_dropped(wm);
}

bool wm_has(const wm_t *wm, const scene_t *scene)
{
    return index_of(wm, scene) >= 0;
}

void wm_invalidate(wm_t *wm, wm_change_t change)
{
    mark_changed(wm, change);
}

wm_change_t wm_pending_change(const wm_t *wm)
{
    return wm->change == WM_CHANGED_BY_SWITCH ? wm->change
           : wm->redraw_policy != WM_CLEAN    ? wm->redraw_policy
                                              : wm->change;
}

void wm_close(wm_t *wm, const scene_t *scene)
{
    int place;
    while ((place = index_of(wm, scene)) >= 0) {
        drop(wm, wm->stack[place]);
        remove_at(wm, place);
    }
    settle(wm);
    /* A scene that had the screen without being in the stack is closed the same way: the stack
     * decides what is shown. */
    if (wm->current == scene || wm->current != top(wm)) {
        show_top(wm);
    }
    discard_dropped(wm);
}

void wm_header_share(int left_width, int right_width, int available, int *left_max, int *right_max)
{
    int half = available / 2;
    if (left_width + right_width <= available) {
        *left_max = left_width;
        *right_max = right_width;
    } else if (right_width <= half) {
        *left_max = available - right_width;
        *right_max = right_width;
    } else if (left_width <= half) {
        *left_max = left_width;
        *right_max = available - left_width;
    } else {
        *left_max = half;
        *right_max = half;
    }
}

void wm_split(const gfx_t *screen, gfx_t *header, gfx_t *content)
{
    gfx_viewport(screen, header, 0, 0, screen->w, WM_HEADER_HEIGHT);
    gfx_viewport(screen, content, 0, WM_HEADER_HEIGHT, screen->w,
                 screen->h - WM_HEADER_HEIGHT - WM_BOTTOM_EDGE);
}

void wm_draw(wm_t *wm, gfx_t *screen)
{
    gfx_clear(screen, false);
    if (wm->current->fullscreen) {
        wm->current->ops->draw(wm->current, screen);
    } else {
        gfx_t header, content;
        wm_split(screen, &header, &content);
        wm->current->ops->draw(wm->current, &content);
        wm->draw_header(&header, wm->current, wm->header_context);
    }
    if (wm->current->inverted) {
        gfx_invert(screen);
    }
}

void wm_shown(wm_t *wm)
{
    wm->change = WM_CLEAN;
    wm->redraw_policy = WM_CLEAN;
}
