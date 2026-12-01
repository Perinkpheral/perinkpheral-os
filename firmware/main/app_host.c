/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "app_host.h"
#include "catalog.h"

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"

#include "app_kv.h"
#include "app_store.h"
#include "app_system.h"
#include "deadlines.h"
#include "host.h"
#include "launcher.h"
#include "storage.h"
#include "events.h"
#include "host_api.h"
#include "net_time.h"
#include "poller.h"
#include "settings.h"

#include <stdlib.h>
#include <string.h>
#include "timers.h"
#include "units.h"

static const char *TAG = "app";

_Static_assert(HOST_TIMER_COUNT == TIMERS_COUNT, "an application gets every timer of the host");

static int64_t uptime_ms(void)
{
    return esp_timer_get_time() / US_PER_MS;
}

/* Drawn once per run. */
static uint32_t boot_id(void)
{
    static uint32_t id;
    while (id == 0) {
        id = esp_random();
    }
    return id;
}

/* A line written by an application, or by the runtime about it, is logged under its
 * name: the log is read without knowing which application had the screen. */
static void log_from_app(int level, const char *text, int length)
{
    const char *name = app_loaded_name();
    const char *colon = name != NULL ? ": " : "";
    if (name == NULL) {
        name = "";
    }
    switch (level) {
    case HOST_LOG_ERROR:
        ESP_LOGE(TAG, "%s%s%.*s", name, colon, length, text);
        break;
    case HOST_LOG_WARN:
        ESP_LOGW(TAG, "%s%s%.*s", name, colon, length, text);
        break;
    case HOST_LOG_DEBUG:
        ESP_LOGD(TAG, "%s%s%.*s", name, colon, length, text);
        break;
    default:
        ESP_LOGI(TAG, "%s%s%.*s", name, colon, length, text);
        break;
    }
}

/* The server setting decides where the application's requests go; the user writes
 * it on the web page and applications only read it. */
static int32_t kv_set(const char *app_name, const char *key, const void *value, int32_t length)
{
    char *manifest = app_store_read_manifest(STORAGE_APPS_ROOT, app_name);
    /* A manifest that cannot be read does not make the setting the application's;
     * only a system application, which has no file, proceeds without one. */
    bool is_system = strncmp(app_name, "sys.", 4) == 0;
    bool is_user_owned = manifest != NULL ? app_manifest_is_server_setting(manifest, key) : !is_system;
    free(manifest);
    if (is_user_owned) {
        ESP_LOGW(TAG, "%s: \"%s\" is the user's to set", app_name, key);
        return HOST_ERR_ARGUMENT;
    }
    return app_kv_set(app_name, key, value, length);
}

static int32_t file_size(const char *app_name, const char *file)
{
    size_t embedded_size;
    if (launcher_system_file(app_name, file, &embedded_size) != NULL) {
        return (int32_t)embedded_size;
    }
    /* Bundled applications have no directory on the applications partition. */
    if (strncmp(app_name, "sys.", 4) == 0) {
        return HOST_ERR_NOT_FOUND;
    }
    long size = app_store_file_size(STORAGE_APPS_ROOT, app_name, file);
    return size == APP_FILE_NOT_FOUND ? HOST_ERR_NOT_FOUND : size < 0 ? HOST_ERR_FAILED : (int32_t)size;
}

static int32_t file_read(const char *app_name, const char *file, int32_t offset, void *bytes,
                         int32_t capacity)
{
    size_t         embedded_size;
    const uint8_t *embedded = launcher_system_file(app_name, file, &embedded_size);
    if (embedded != NULL) {
        if (offset < 0 || (size_t)offset > embedded_size) {
            return 0;
        }
        size_t count = embedded_size - (size_t)offset;
        if (count > (size_t)capacity) {
            count = (size_t)capacity;
        }
        memcpy(bytes, embedded + offset, count);
        return (int32_t)count;
    }
    if (strncmp(app_name, "sys.", 4) == 0) {
        return HOST_ERR_NOT_FOUND;
    }
    long count = app_store_read_file(STORAGE_APPS_ROOT, app_name, file, offset, bytes, (size_t)capacity);
    return count == APP_FILE_NOT_FOUND ? HOST_ERR_NOT_FOUND : count < 0 ? HOST_ERR_FAILED : (int32_t)count;
}

static int32_t file_write(const char *app_name, const char *file, int32_t offset, const void *bytes,
                          int32_t length)
{
    switch (app_store_write_file(STORAGE_APPS_ROOT, app_name, file, offset, bytes, (size_t)length)) {
    case APP_WRITE_OK:
        return HOST_OK;
    case APP_WRITE_REFUSED:
        return HOST_ERR_ARGUMENT;
    case APP_WRITE_NO_SPACE:
        return HOST_ERR_NO_SPACE;
    case APP_WRITE_FAILED:
        break;
    }
    return HOST_ERR_FAILED;
}

static void notify(int intent)
{
    if (!events_post_intent(intent)) {
        ESP_LOGW(TAG, "the queue is full: applications are not told (%d)", intent);
    }
}

void app_host_notify_time_changed(void)
{
    notify(HOST_INTENT_TIME_CHANGED);
}

void app_host_notify_network_up(void)
{
    notify(HOST_INTENT_NETWORK_UP);
}

void app_host_notify_started(void)
{
    notify(HOST_INTENT_STARTED);
}

/* Recurring alarms: period and next due time in uptime, so a late call does not
 * delay the following ones. A restart clears them with the alarms. */
typedef struct {
    uint32_t app_id; /* 0: free */
    int      alarm;
    int32_t  every_s;
    int64_t  due_uptime_ms;
} recurring_t;
static recurring_t s_recurring[HOST_ALARM_REPEATING_MAX];

static recurring_t *recurring_of(uint32_t app_id, int alarm)
{
    for (int i = 0; i < HOST_ALARM_REPEATING_MAX; i++) {
        if (s_recurring[i].app_id == app_id && s_recurring[i].alarm == alarm) {
            return &s_recurring[i];
        }
    }
    return NULL;
}

static void clear_recurrence(uint32_t app_id, int alarm)
{
    recurring_t *recurring = recurring_of(app_id, alarm);
    if (recurring != NULL) {
        recurring->app_id = 0;
    }
}

static uint32_t id_of(const char *app_name)
{
    const app_manifest_t *app = launcher_find(app_name);
    return app != NULL ? app->id : 0;
}

static bool alarm_set_every(const char *app_name, int alarm, int32_t every_s, int32_t first_in_s)
{
    uint32_t app_id = id_of(app_name);
    if (app_id == 0) {
        return false;
    }
    recurring_t *recurring = recurring_of(app_id, alarm);
    if (recurring == NULL) {
        for (int i = 0; recurring == NULL && i < HOST_ALARM_REPEATING_MAX; i++) {
            if (s_recurring[i].app_id == 0) {
                recurring = &s_recurring[i];
            }
        }
    }
    int64_t first_ms = (int64_t)first_in_s * MS_PER_SECOND;
    if (recurring == NULL || !deadlines_set_in(DEADLINE_ALARM, app_id, alarm, first_ms)) {
        return false;
    }
    *recurring = (recurring_t){ app_id, alarm, every_s, uptime_ms() + first_ms };
    return true;
}

void app_host_alarm_rang(uint32_t app_id, int alarm)
{
    recurring_t *recurring = recurring_of(app_id, alarm);
    if (recurring == NULL) {
        return;
    }
    int64_t every_ms = (int64_t)recurring->every_s * MS_PER_SECOND;
    int64_t now_ms = uptime_ms();
    int64_t next_ms = recurring->due_uptime_ms + every_ms;
    /* Skip missed periods when even the following occurrence is overdue. */
    if (next_ms <= now_ms || next_ms > now_ms + every_ms) {
        next_ms = now_ms + every_ms;
    }
    if (deadlines_set_in(DEADLINE_ALARM, app_id, alarm, next_ms - now_ms)) {
        recurring->due_uptime_ms = next_ms;
    } else {
        recurring->app_id = 0;
    }
}

void app_host_keep_recurring_only(const uint32_t *app_ids, int count)
{
    for (int i = 0; i < HOST_ALARM_REPEATING_MAX; i++) {
        bool is_kept = false;
        for (int kept = 0; kept < count; kept++) {
            is_kept = is_kept || s_recurring[i].app_id == app_ids[kept];
        }
        if (!is_kept) {
            s_recurring[i].app_id = 0;
        }
    }
}

static void header_set_status(const char *app_name, int side, int icon, const char *text)
{
    uint32_t app_id = id_of(app_name);
    if (app_id != 0) {
        host_set_header_status(app_id, side, icon, text);
    }
}

/* Application alarm: a deadline under the application's id. `when` is seconds from
 * now (0 cancels) or, with is_absolute, unix seconds. */
static bool alarm_set(const char *app_name, int alarm, int64_t when, bool is_absolute)
{
    uint32_t app_id = id_of(app_name);
    if (app_id == 0) {
        return false;
    }
    clear_recurrence(app_id, alarm); /* a one-shot alarm clears the recurrence */
    if (is_absolute) {
        return deadlines_set_at(DEADLINE_ALARM, app_id, alarm, when * MS_PER_SECOND);
    }
    if (when == 0) {
        deadlines_cancel(DEADLINE_ALARM, app_id, alarm);
        return true;
    }
    return deadlines_set_in(DEADLINE_ALARM, app_id, alarm, when * MS_PER_SECOND);
}

static bool s_dithers = true;

/* Propagates the settings applications see: grey levels, and the time when the
 * zone differs. */
static void follow_settings(const appconf_t *before, const appconf_t *now)
{
    s_dithers = now->dither != 0;
    if (strcmp(before->tz, now->tz) != 0) {
        app_host_notify_time_changed();
    }
}

void app_host_start(const appconf_t *settings)
{
    s_dithers = settings->dither != 0;
    settings_watch(follow_settings);
}

static bool dithers(void)
{
    return s_dithers;
}

static const char *language(void)
{
    static char code[APPCONF_LANGUAGE_MAX + 1];
    appconf_t   settings;
    settings_read(&settings);
    strlcpy(code, settings.language, sizeof code);
    return code;
}

static const char *firmware_version(void)
{
    return esp_app_get_description()->version;
}

/* The application runs on the main event loop, the only writer of its store. */
static int unset_settings(const char *app_name)
{
    char *manifest = app_store_read_manifest(STORAGE_APPS_ROOT, app_name);
    if (manifest == NULL) {
        return -1; /* a system application: it says what it lacks itself */
    }
    int unset = app_manifest_unset_settings(manifest, app_kv_setting_state, (void *)app_name);
    free(manifest);
    return unset;
}

const app_services_t *app_host_services(void)
{
    static const app_services_t SERVICES = {
        .firmware_version = firmware_version,
        .unix_time = net_time_now,
        .time_zone_offset = net_time_zone_offset,
        .time_zone_offset_at = net_time_zone_offset_at,
        .uptime_ms = uptime_ms,
        .boot_id = boot_id,
        .log_write = log_from_app,
        .timer_set = timers_set,
        .kv_get = app_kv_get_or_default,
        .kv_set = kv_set,
        .dithers = dithers,
        .poll_run = poller_poll_now,
        .http_send = poller_request,
        .poll_set_interval = poller_set_interval,
        .alarm_set = alarm_set,
        .alarm_set_every = alarm_set_every,
        .header_set_status = header_set_status,
        .notification_post = host_notify,
        .language = language,
        .file_size = file_size,
        .file_read = file_read,
        .file_write = file_write,
        .system_info = app_system_info,
        .system_setting_get = app_system_setting_get,
        .system_setting_set = app_system_setting_set,
        .system_setting_range = app_system_setting_range,
        .system_time_set = app_system_time_set,
        .system_app_list = app_system_app_list,
        .system_app_title = app_system_app_title,
        .system_app_remove = app_system_app_remove,
        .system_app_default = app_system_app_default,
        .system_app_set_default = app_system_app_set_default,
        .system_do = app_system_do,
        .unset_settings = unset_settings,
    };
    return &SERVICES;
}
