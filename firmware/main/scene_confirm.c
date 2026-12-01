/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "scenes.h"

#include <stddef.h>

#include "notice.h"
#include "words.h"

/* A network request for an irreversible action. OK confirms; BACK, the menu and
 * silence decline. */
typedef struct {
    scene_t          scene;
    const char      *first;
    const char      *second;
    int              icon;
    const char      *action;
    scenes_answer_fn answer;
} confirm_scene_t;

/* Only the first answer counts: the scene leaves the screen after a press, which
 * reports "no". */
static scene_reaction_t confirm_button(scene_t *scene, scene_button_t button, scene_press_t press)
{
    const confirm_scene_t *confirm = (const confirm_scene_t *)scene;
    scene_reaction_t       reaction = { SCENE_IGNORED, NULL };
    if (press != SCENE_PRESS_SHORT) {
        return reaction;
    }
    if (button == SCENE_BUTTON_OK) {
        confirm->answer(true);
    } else if (button == SCENE_BUTTON_BACK) {
        confirm->answer(false);
    }
    return reaction;
}

/* The screen was taken with the question open: not confirmed. */
static void confirm_leave(scene_t *scene)
{
    ((const confirm_scene_t *)scene)->answer(false);
}

static void confirm_draw(scene_t *scene, gfx_t *surface)
{
    const confirm_scene_t *confirm = (const confirm_scene_t *)scene;
    const notice_t         notice = {
        .first = confirm->first,
        .second = confirm->second,
        .icon = confirm->icon,
        .ok = confirm->action,
        .back = word(WORD_CANCEL),
    };
    notice_draw(surface, &notice);
}

static const scene_ops_t CONFIRM_OPS = {
    .leave = confirm_leave,
    .button = confirm_button,
    .draw = confirm_draw,
};

scene_t *scene_confirm(const char *first, const char *second, int icon, const char *action,
                       scenes_answer_fn answer)
{
    static confirm_scene_t confirm = {
        .scene = { .ops = &CONFIRM_OPS, .fullscreen = true, .asks_once = true },
    };
    confirm.first = first;
    confirm.second = second;
    confirm.icon = icon;
    confirm.action = action;
    confirm.answer = answer;
    /* The next question reuses this scene: its own number keeps a press made for the
     * previous question from answering it. */
    uint32_t question = confirm.scene.question;
    confirm.scene.question = question == UINT32_MAX ? 1 : question + 1;
    return &confirm.scene;
}
