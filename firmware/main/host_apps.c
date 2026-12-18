/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * The main event loop and the installed applications: list reloads,
 * delivery of answers, alarms and intents on or off the screen, and the
 * header sides an application keeps while off the screen.
 */
#include <stdio.h>
#include <string.h>

#include "host.h"
#include "host_private.h"
#include "header.h"

#include "esp_log.h"
#include "esp_timer.h"

#include "app_host.h"
#include "app_kv.h"
#include "app_manifest.h"
#include "app_scene.h"
#include "deadlines.h"
#include "host_api.h"
#include "launcher.h"
#include "poller.h"
#include "units.h"

static const char *TAG = "host";

/* ---- header ---- */
static header_state_t s_header_kept;

void host_set_header_status(uint32_t app_id, int side, int icon, const char *text)
{
    if (header_set(&s_header_kept, app_id, side, icon, text)) {
        wm_invalidate(&host_wm, WM_CHANGED_BY_DATA);
    }
}

const header_state_t *host_header_state(void)
{
    return &s_header_kept;
}

/* ---- application list ---- */

/* The list reload frees an application's scene: no reference to it may remain. */
static void drop_app_scene(scene_t *scene, void *context)
{
    (void)context;
    wm_close(&host_wm, scene);
    if (host_delivery.answer_owner == scene) {
        host_delivery.answer_owner = NULL;
        host_delivery.answer_instance = 0;
    }
    if (host_delivery.in_background == scene) {
        /* A piecewise answer in progress loses its recipient; the scene it suspended is
         * resumed. */
        app_delivery_init(&host_delivery);
        app_scene_end_background(scene); /* unloaded first: one instance at a time */
        wm_resume(&host_wm);
    }
}

/* Removes the alarms of applications no longer installed. */
static void remove_orphan_alarms(void)
{
    int                   count;
    const app_manifest_t *installed = launcher_installed(&count);
    uint32_t              ids[LAUNCHER_INSTALLED_MAX];
    for (int i = 0; i < count; i++) {
        ids[i] = installed[i].id;
    }
    deadlines_keep_only(DEADLINE_ALARM, ids, count);
    app_host_keep_recurring_only(ids, count);
    if (header_keep_only(&s_header_kept, ids, count)) {
        wm_invalidate(&host_wm, WM_CHANGED_BY_DATA);
    }
}

void host_close_app(const char *app_name)
{
    scene_t *scene = launcher_app_scene(app_name);
    if (scene == NULL) {
        return;
    }
    /* An answer taken off the screen is not in the stack, and closing it there changes
     * nothing on the screen: it is ended here. */
    if (host_delivery.in_background == scene) {
        host_end_background_answer();
    }
    wm_close(&host_wm, scene);
}

static void notify_new_versions(void);

void host_reload_apps(void)
{
    /* An application loaded off the screen for an answer is unloaded before any scene
     * is closed: closing the one on the screen may enter the one under it, and only one
     * instance exists at a time. */
    host_end_background_answer();
    /* The application on the screen is reopened after the reload if it is still
     * installed. */
    char        kept[APP_NAME_MAX + 1] = "";
    const char *current = launcher_app_name(host_wm.current);
    if (current != NULL) {
        strlcpy(kept, current, sizeof kept);
    }
    /* Nothing of the poller's is held meanwhile: the applications that leave the screen
     * here run their last handlers, and those may ask the poller for something. */
    launcher_reload(drop_app_scene, NULL);
    poller_reload();
    remove_orphan_alarms();
    host_renew_menu();
    scene_t *again = kept[0] != '\0' ? launcher_app_scene(kept) : NULL;
    if (again != NULL && host_wm.current != again) {
        wm_open_from_home(&host_wm, again);
    }
    wm_invalidate(&host_wm, WM_CHANGED_URGENTLY);
    notify_new_versions();
}

void host_open_installed_app(const char *app_name)
{
    scene_t *scene = launcher_app_scene(app_name);
    if (scene != NULL) {
        host_open_from_menu(scene);
    }
}

launcher_order_result_t host_set_menu_order(const char *const *names, int count)
{
    if (scene_menu_moving()) {
        return LAUNCHER_ORDER_MOVING;
    }
    const char             *kept = scene_menu_selected_name();
    launcher_order_result_t result = launcher_reorder_apps(names, count);
    if (result == LAUNCHER_ORDER_KEPT) {
        scene_menu_entries_changed(kept);
        /* An application on the screen must not blink for a menu it does not show. */
        if (host_wm.current == host_menu) {
            wm_invalidate(&host_wm, WM_CHANGED_URGENTLY);
        }
    }
    return result;
}

static bool s_reload_is_due;
/* An application another one asked to remove: not from inside that one's handler,
 * where closing the scene removed could unload the interpreter running the handler. */
static char s_removing[APP_NAME_MAX + 1];

void host_reload_apps_later(void)
{
    s_reload_is_due = true;
}

bool host_remove_app_later(const char *app_name)
{
    if (s_removing[0] != '\0') {
        return false;
    }
    snprintf(s_removing, sizeof s_removing, "%s", app_name);
    s_reload_is_due = true;
    return true;
}

void host_apps_after_event(void)
{
    if (s_removing[0] != '\0') {
        host_close_app(s_removing);
        if (launcher_remove(s_removing, false)) {
            ESP_LOGI(TAG, "\"%s\" removed", s_removing);
        } else {
            ESP_LOGW(TAG, "\"%s\" could not be removed", s_removing);
        }
        s_removing[0] = '\0';
    }
    if (s_reload_is_due) {
        /* Asked for from inside a handler, which has returned by now. */
        s_reload_is_due = false;
        host_reload_apps();
    }
}

/* ---- deliveries ---- */

/* An answer is being delivered to an application that is not on the screen: the scene
 * on the screen is suspended and resumed after. */
static bool s_is_delivering;

bool host_is_delivering(void)
{
    return s_is_delivering;
}

/* Whether the last host_deliver() found no instance to take its delivery. */
static bool s_delivery_was_lost;

bool host_delivery_was_lost(void)
{
    return s_delivery_was_lost;
}

bool host_deliver(const char *app_name, const app_delivery_t *delivery)
{
    scene_t *owner = launcher_app_scene(app_name);
    s_delivery_was_lost = false;
    if (owner == NULL) {
        return false;
    }
    /* An alarm, an intent or a settings change for another application during a
     * piecewise answer ends that answer, as a press does, and its poll is retried later:
     * only one instance exists at a time. */
    if (delivery->kind != APP_DELIVERY_PIECE && host_delivery.is_mid_answer &&
        host_delivery.in_background != NULL && host_delivery.in_background != owner) {
        host_end_background_answer();
    }
    s_is_delivering = true;
    app_abandoned_t abandoned = app_deliver(&host_delivery, &host_wm, owner, delivery,
                                            esp_timer_get_time() / US_PER_MS);
    s_is_delivering = false;
    s_delivery_was_lost = abandoned.lost;
    if (abandoned.owner != NULL) {
        const char *interrupted = launcher_app_name(abandoned.owner);
        if (interrupted != NULL) {
            poller_answer_was_abandoned(interrupted, abandoned.request);
        }
    }
    return !abandoned.rest_unwanted;
}

/* Delivers a due alarm to its application like an answer. */
void host_ring_alarm(uint32_t app_id, int alarm_number)
{
    const app_manifest_t *app = launcher_find_id(app_id);
    if (app != NULL) {
        app_host_alarm_rang(app_id, alarm_number);
        app_delivery_t alarm = { .kind = APP_DELIVERY_ALARM, .request = alarm_number };
        host_deliver(app->name, &alarm);
    }
}

static bool record_loaded_version(void *context)
{
    const app_manifest_t *app = context;
    return app != NULL && app_kv_set_run_id(app->name, app->id);
}

/* An application that has not run on the device before, or ran as another version,
 * receives APP_DELIVERY_INSTALLED or APP_DELIVERY_UPDATED once; it is loaded for the
 * delivery when not on the screen. */
static void notify_new_versions(void)
{
    int                   count;
    const app_manifest_t *installed = launcher_installed(&count);
    struct {
        char     name[APP_NAME_MAX + 1];
        uint32_t id;
        bool     is_update;
    } changed[LAUNCHER_INSTALLED_MAX];
    int changed_count = 0;
    for (int i = 0; i < count && changed_count < LAUNCHER_INSTALLED_MAX; i++) {
        uint32_t seen;
        if (app_kv_run_id(installed[i].name, &seen) && seen != installed[i].id) {
            strcpy(changed[changed_count].name, installed[i].name);
            changed[changed_count].id = installed[i].id;
            changed[changed_count++].is_update = seen != 0;
        }
    }
    for (int i = 0; i < changed_count; i++) {
        /* Consumed only after loading, before calling the handler: a load failure can
         * retry, a trap cannot cause a notification loop. */
        ESP_LOGI(TAG, "%s: %s", changed[i].name, changed[i].is_update ? "updated" : "installed");
        app_delivery_t delivery = { .loaded = record_loaded_version,
                                    .loaded_context = (void *)launcher_find(changed[i].name),
                                    .kind = changed[i].is_update ? APP_DELIVERY_UPDATED
                                                                 : APP_DELIVERY_INSTALLED };
        host_deliver(changed[i].name, &delivery);
    }
}

/* Delivers the intent to every subscribed application, loading each for the delivery.
 * Applications not subscribed are not loaded. At a start, APP_DELIVERY_INSTALLED and
 * APP_DELIVERY_UPDATED go before HOST_INTENT_STARTED. */
void host_notify_intent(int intent)
{
    if (intent == HOST_INTENT_STARTED) {
        notify_new_versions();
    }
    int                   count;
    const app_manifest_t *installed = launcher_installed(&count);
    /* Names first: a delivery does not change the list, but the list is not this
     * function's to hold on to across calls into applications. */
    char names[LAUNCHER_INSTALLED_MAX][APP_NAME_MAX + 1];
    int  asked = 0;
    for (int i = 0; i < count; i++) {
        if ((installed[i].intents & (1u << intent)) != 0) {
            strcpy(names[asked++], installed[i].name);
        }
    }
    app_delivery_t changed = { .kind = APP_DELIVERY_INTENT, .request = intent };
    for (int i = 0; i < asked; i++) {
        host_deliver(names[i], &changed);
    }
}
