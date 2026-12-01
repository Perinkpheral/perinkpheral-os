/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "words.h"
#include "app_scene.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "app_store.h"
#include "notice.h"
#include "host_api.h"

typedef struct {
    scene_t               scene;
    const app_manifest_t *manifest;
    const char           *store_root;
    const app_services_t *services;
    const uint8_t        *in_place; /* module run where it lies (firmware, code partition), not copied */
    size_t                in_place_size;
    const uint8_t        *module;     /* module bytes while the application runs */
    app_t                *app;        /* NULL while not on the screen or not loadable */
    uint64_t              instance;   /* changes on reload even if malloc reuses the address */
    const char           *load_error; /* why app is NULL although the scene is on the screen */
    bool                  needs_memory;
    /* Header texts as the application last gave them; they outlive the instance, which is unloaded
     * for a delivery to another one. */
    char          header[HOST_HEADER_RIGHT + 1][HOST_HEADER_TEXT_MAX + 1];
    app_session_t session; /* user position while the scene is in the stack */
} app_scene_t;

/* Takes over the application's current header; true when it differs from the scene's. An
 * application that is not running has none. */
static bool copy_header(app_scene_t *self)
{
    bool inverted = self->app != NULL && !app_has_stopped(self->app) && app_screen_inverted(self->app);
    bool changed = self->scene.inverted != inverted;
    self->scene.inverted = inverted;
    for (int side = HOST_HEADER_LEFT; side <= HOST_HEADER_RIGHT; side++) {
        const char *text = self->app != NULL && !app_has_stopped(self->app) ? app_header_text(self->app, side)
                                                                            : "";
        if (strcmp(self->header[side], text) != 0) {
            strcpy(self->header[side], text);
            changed = true;
        }
    }
    self->scene.header_left = self->header[HOST_HEADER_LEFT][0] != '\0' ? self->header[HOST_HEADER_LEFT]
                                                                        : NULL;
    self->scene.header_right = self->header[HOST_HEADER_RIGHT][0] != '\0' ? self->header[HOST_HEADER_RIGHT]
                                                                          : NULL;
    return changed;
}

static void cancel_timers(const app_services_t *services)
{
    for (int id = 0; id < HOST_TIMER_COUNT; id++) {
        services->timer_set(id, 0);
    }
}

static void release_module(app_scene_t *self)
{
    if (self->in_place == NULL) {
        free((uint8_t *)self->module);
    }
    self->module = NULL;
}

/* Reads the module and starts it. False, with load_error set, on failure; true also when already
 * loaded. */
static bool load(app_scene_t *self)
{
    if (self->module != NULL) {
        return self->app != NULL;
    }
    self->load_error = NULL;
    self->needs_memory = false;
    /* Made with a newer SDK than this firmware: it may call what the firmware lacks. The firmware
     * is out of date. */
    const char *firmware = self->services != NULL && self->services->firmware_version != NULL
                               ? self->services->firmware_version()
                               : NULL;
    if (!app_manifest_runs_on(self->manifest, firmware)) {
        self->load_error = word(WORD_UPDATE_THE_FIRMWARE);
        return false;
    }
    size_t module_size = self->in_place_size;
    errno = 0;
    self->module = self->in_place != NULL
                       ? self->in_place
                       : app_store_read_module(self->store_root, self->manifest->name, &module_size);
    if (self->module == NULL) {
        self->needs_memory = errno == ENOMEM;
        self->load_error = word(self->needs_memory ? WORD_OUT_OF_MEMORY : WORD_FILE_NOT_FOUND);
        return false;
    }
    unsigned grants = (self->manifest->system ? APP_GRANT_SYSTEM : 0) |
                      (self->manifest->writes_files ? APP_GRANT_FILES : 0) |
                      (self->manifest->fullscreen ? APP_GRANT_FULLSCREEN : 0);
    switch (app_load(self->manifest->name, self->manifest->abi, self->module, module_size, grants,
                     self->services, &self->app)) {
    case APP_OK:
        app_response_policy(self->app, self->manifest);
        self->instance++;
        return true;
    case APP_ERR_NO_MEMORY:
        self->needs_memory = true;
        self->load_error = word(WORD_OUT_OF_MEMORY);
        break;
    case APP_ERR_NO_AREA:
        self->load_error = word(WORD_APP_MEMORY_UNAVAILABLE);
        break;
    case APP_ERR_OTHER_API:
        /* Made for another host, most likely after a firmware update. The catalog has the right
         * one. */
        self->load_error = word(WORD_UPDATE_THE_APP);
        break;
    case APP_ERR_BAD_MODULE:
        self->load_error = word(WORD_INVALID_APP);
        break;
    }
    release_module(self);
    return false;
}

static void unload(app_scene_t *self)
{
    /* The only place an instance ends, so the only place app_on_terminate() is called: the scene
     * left the screen, its background delivery is complete, the device is stopping, or the
     * application is being removed. */
    if (self->app != NULL) {
        app_terminate(self->app);
    }
    app_unload(self->app);
    self->app = NULL;
    release_module(self);
}

/* Question of the request: a new number per question, 0 when the request asks none. */
static void read_question(app_scene_t *self, int flags)
{
    static uint32_t questions;
    if ((flags & HOST_REDRAW_QUESTION) == 0) {
        self->scene.question = 0;
    } else {
        questions = questions == UINT32_MAX ? 1 : questions + 1;
        self->scene.question = questions;
    }
}

static void app_scene_enter(scene_t *scene)
{
    app_scene_t *self = (app_scene_t *)scene;
    bool         was_loaded = self->module != NULL;
    self->session.is_closed = false; /* in the stack again, or for the first time */
    if (load(self) && !was_loaded) {
        app_attach_session(self->app, &self->session, true);
        app_focus(self->app);
        /* Restoring a session keeps its question. Consume this redraw before a button can ask a
         * different question, even when the restored frame is not drawn yet. */
        if (app_take_redraw_request(self->app)) {
            int flags = app_take_redraw_flags(self->app);
            if (scene->question == 0 || (flags & HOST_REDRAW_QUESTION) == 0) {
                read_question(self, flags);
            }
        }
    }
    copy_header(self);
}

static void app_scene_discard(scene_t *scene)
{
    app_scene_t *self = (app_scene_t *)scene;
    free(self->session.bytes);
    self->session.bytes = NULL;
    self->session.length = 0;
    self->session.screen_inverted = false;
    self->scene.inverted = false;
    self->scene.question = 0; /* a question it waited with is over too */
    /* Still loaded and about to leave: its blur must not write the session back. */
    self->session.is_closed = self->app != NULL;
}

static void app_scene_leave(scene_t *scene)
{
    app_scene_t *self = (app_scene_t *)scene;
    if (self->app == NULL) {
        return;
    }
    app_blur(self->app);
    unload(self);
    /* After its last handler: a timer set in app_on_terminate() would outlive the application and
     * fire into another one. */
    cancel_timers(self->services);
}

static bool is_running(const app_scene_t *self)
{
    return self->app != NULL && !app_has_stopped(self->app);
}

/* Requests made while the handler ran. */
static scene_reaction_t reaction_of(app_scene_t *self)
{
    scene_reaction_t reaction = { SCENE_IGNORED, NULL };
    /* A new header text is a new picture, requested or not. */
    if (copy_header(self)) {
        reaction.kind = SCENE_REDRAW;
    }
    if (app_take_exit_request(self->app)) {
        reaction.kind = SCENE_BACK;
    } else if (app_take_redraw_request(self->app)) {
        int flags = app_take_redraw_flags(self->app);
        read_question(self, flags);
        reaction.kind = (flags & HOST_REDRAW_CLEAN)      ? SCENE_REDRAW_CLEAN
                        : (flags & HOST_REDRAW_NO_BLINK) ? SCENE_REDRAW_NO_BLINK
                        : (flags & HOST_REDRAW_SOON)     ? SCENE_REDRAW_SOON
                                                         : SCENE_REDRAW;
    }
    return reaction;
}

static scene_reaction_t app_scene_button(scene_t *scene, scene_button_t button, scene_press_t press)
{
    app_scene_t *self = (app_scene_t *)scene;
    if (!is_running(self)) {
        /* Nothing answers there any more: a press leaves. Only the press as a whole - leaving on
         * the way down would hand the rest of it to the menu, which would open this application
         * again. */
        scene_reaction_t reaction = { press == SCENE_PRESS_SHORT ? SCENE_BACK : SCENE_IGNORED, NULL };
        return reaction;
    }
    if (button == SCENE_BUTTON_BACK && press == SCENE_PRESS_SHORT) {
        /* BACK is the way out. An application with pages of its own takes the press (app_on_back)
         * and leaves from its first page itself; any other is left here without being asked. */
        if (!app_handles_back(self->app)) {
            scene_reaction_t leaving = { SCENE_BACK, NULL };
            return leaving;
        }
        app_back(self->app);
        return reaction_of(self);
    }
    static const int BTN_ACTION_FOR[] = {
        [SCENE_PRESS_DOWN] = BTN_KEYDOWN,
        [SCENE_PRESS_UP] = BTN_KEYUP,
        [SCENE_PRESS_SHORT] = BTN_PRESSED,
        [SCENE_PRESS_LONG] = BTN_LONG_PRESSED,
    };
    static const int BTN_FOR[] = {
        [SCENE_BUTTON_UP] = BTN_UP,
        [SCENE_BUTTON_OK] = BTN_OK,
        [SCENE_BUTTON_DOWN] = BTN_DOWN,
        [SCENE_BUTTON_BACK] = BTN_BACK,
    };
    app_button(self->app, BTN_FOR[button], BTN_ACTION_FOR[press]);
    return reaction_of(self);
}

static scene_reaction_t app_scene_timer(scene_t *scene, int timer_id)
{
    app_scene_t     *self = (app_scene_t *)scene;
    scene_reaction_t ignored = { SCENE_IGNORED, NULL };
    if (!is_running(self)) {
        return ignored;
    }
    app_timer(self->app, timer_id);
    return reaction_of(self);
}

/* The application is not running: shows its title, what became of it, why, and the one thing to do. */
static void draw_message(gfx_t *surface, const char *title, const char *what, const char *why)
{
    const notice_t notice = {
        .first = title,
        .second = what,
        .detail = why,
        .icon = GFX_ICON_WARNING,
        .back = word(WORD_CLOSE),
    };
    notice_draw(surface, &notice);
}

static void app_scene_draw(scene_t *scene, gfx_t *surface)
{
    app_scene_t *self = (app_scene_t *)scene;
    if (self->app == NULL) {
        scene->inverted = false;
        draw_message(surface, self->manifest->title, word(WORD_CANNOT_START), self->load_error);
        return;
    }
    if (!app_has_stopped(self->app)) {
        /* Drawing answers every request made so far, including one made in app_on_load() or
         * app_on_focus(): a question asked there is a question. */
        if (app_take_redraw_request(self->app)) {
            read_question(self, app_take_redraw_flags(self->app));
        }
        app_draw(self->app, surface);
        copy_header(self);
        app_take_redraw_request(self->app);
        app_take_redraw_flags(self->app);
    }
    if (app_has_stopped(self->app)) {
        scene->inverted = false;
        /* Drawn over whatever it managed to draw before it stopped. */
        gfx_clear(surface, false);
        draw_message(surface, self->manifest->title, word(WORD_CRASHED), app_stop_reason(self->app));
    }
}

static const scene_ops_t APP_SCENE_OPS = {
    .enter = app_scene_enter,
    .leave = app_scene_leave,
    .discard = app_scene_discard,
    .button = app_scene_button,
    .timer = app_scene_timer,
    .draw = app_scene_draw,
};

static bool is_app_scene(const scene_t *scene)
{
    return scene != NULL && scene->ops == &APP_SCENE_OPS;
}

app_t *app_scene_loaded_app(scene_t *scene)
{
    app_scene_t *self = (app_scene_t *)scene;
    return is_app_scene(scene) ? self->app : NULL;
}

uint64_t app_scene_instance(scene_t *scene)
{
    app_scene_t *self = (app_scene_t *)scene;
    return is_app_scene(scene) && self->app != NULL ? self->instance : 0;
}

bool app_scene_needs_memory(scene_t *scene)
{
    app_scene_t *self = (app_scene_t *)scene;
    return is_app_scene(scene) && self->needs_memory;
}

app_t *app_scene_app(scene_t *scene)
{
    app_scene_t *self = (app_scene_t *)scene;
    return is_app_scene(scene) && is_running(self) ? self->app : NULL;
}

scene_reaction_t app_scene_take_reaction(scene_t *scene)
{
    scene_reaction_t ignored = { SCENE_IGNORED, NULL };
    app_scene_t     *self = (app_scene_t *)scene;
    if (!is_app_scene(scene) || self->app == NULL) {
        return ignored;
    }
    /* Data is no reason to leave: only a button or a timer may ask for that. */
    app_take_exit_request(self->app);
    return reaction_of(self);
}

app_t *app_scene_begin_background(scene_t *scene)
{
    app_scene_t *self = (app_scene_t *)scene;
    if (!is_app_scene(scene) || self->module != NULL) {
        return NULL; /* on the screen: nothing to do in the background */
    }
    if (!load(self)) {
        return NULL;
    }
    app_attach_session(self->app, &self->session, false);
    return self->app;
}

void app_scene_end_background(scene_t *scene)
{
    app_scene_t *self = (app_scene_t *)scene;
    if (is_app_scene(scene) && self->module != NULL) {
        /* It never had the screen: no blur. A timer it set would fire into a scene that never set
         * it. */
        unload(self);
        cancel_timers(self->services);
    }
}

static scene_t *init_scene(app_scene_t *self, const app_manifest_t *manifest, const char *store_root,
                           const uint8_t *wasm, size_t wasm_size, const app_services_t *services)
{
    self->scene.ops = &APP_SCENE_OPS;
    self->scene.fullscreen = manifest->fullscreen;
    self->manifest = manifest;
    self->store_root = store_root;
    self->services = services;
    self->in_place = wasm;
    self->in_place_size = wasm_size;
    return &self->scene;
}

scene_t *app_scene_borrow(const app_manifest_t *manifest, const char *store_root, const uint8_t *wasm,
                          size_t wasm_size, const app_services_t *services)
{
    app_scene_t *self = calloc(1, sizeof *self);
    return self ? init_scene(self, manifest, store_root, wasm, wasm_size, services) : NULL;
}

static scene_t *create_owned(const app_manifest_t *manifest, const char *store_root, const uint8_t *wasm,
                             size_t wasm_size, const app_services_t *services)
{
    struct {
        app_scene_t    scene;
        app_manifest_t manifest;
    } *owned = calloc(1, sizeof *owned);
    if (!owned) {
        return NULL;
    }
    owned->manifest = *manifest;
    return init_scene(&owned->scene, &owned->manifest, store_root, wasm, wasm_size, services);
}

scene_t *app_scene_create(const app_manifest_t *manifest, const char *store_root,
                          const app_services_t *services)
{
    return create_owned(manifest, store_root, NULL, 0, services);
}

void app_scene_destroy(scene_t *scene)
{
    app_scene_t *self = (app_scene_t *)scene;
    if (!is_app_scene(scene)) {
        return;
    }
    if (self->module != NULL) {
        unload(self);
    }
    free(self->session.bytes);
    free(self);
}

scene_t *app_scene_create_in_place(const app_manifest_t *manifest, const uint8_t *wasm, size_t wasm_size,
                                   const app_services_t *services)
{
    return create_owned(manifest, NULL, wasm, wasm_size, services);
}
