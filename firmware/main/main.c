/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "mdns.h"

#include "memory.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "sdkconfig.h"

#include "app_code.h"
#include "glyphs.h"
#include "words.h"
#include "app_host.h"
#include "app_system.h"
#include "m3_area.h"
#include "poller.h"
#include "power.h"
#include "app_kv.h"
#include "appconf.h"
#include "board.h"
#include "buttons.h"
#include "devconsole.h"
#include "display.h"
#include "events.h"
#include "host.h"
#include "log_capture.h"
#include "low_battery.h"
#include "reset.h"
#include "net_time.h"
#include "crash_note.h"
#include "ota.h"
#include "settings.h"
#include "app_install.h"
#include "app_update.h"
#include "status.h"
#include "storage.h"
#include "sysinfo.h"
#include "web_server.h"
#include "wifi.h"

static const char *TAG = "main";

#define WEB_PORT 80

/* The device responds to <hostname>.local and advertises a page. An mDNS failure is
 * logged and does not stop the start: the IP address still works.
 *
 * The responder runs while the device is reachable (power.h): always while plugged,
 * for the awake period after a press while saving. Its own timer wakes the chip
 * ten times a second while it runs, with or without radio, which a battery-powered
 * device cannot afford between polls. */
static SemaphoreHandle_t s_name_lock;
static bool              s_name_is_announced;

static void announce_name(bool is_wanted)
{
    wifi_status_t wifi;
    wifi_get_status(&wifi);
    /* With the radio off no client can receive it, and the timer would still run. */
    is_wanted = is_wanted && wifi_phase_has_radio(wifi.phase);
    xSemaphoreTake(s_name_lock, portMAX_DELAY);
    if (is_wanted && !s_name_is_announced) {
        static appconf_t settings; /* too large for a stack; under the lock */
        settings_read(&settings);
        esp_err_t err = mdns_init();
        if (err == ESP_OK) {
            err = mdns_hostname_set(settings.hostname);
        }
        if (err == ESP_OK) {
            err = mdns_instance_name_set(settings.device_name);
        }
        if (err == ESP_OK) {
            err = mdns_service_add(NULL, "_http", "_tcp", WEB_PORT, NULL, 0);
        }
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "the name is not announced: %s", esp_err_to_name(err));
        }
        s_name_is_announced = true;
    } else if (!is_wanted && s_name_is_announced) {
        mdns_free();
        s_name_is_announced = false;
    }
    xSemaphoreGive(s_name_lock);
}

/* The wall clock was set to another time, by the network or by hand. Alarms for a
 * time of day follow it. HOST_INTENT_TIME_CHANGED is sent only for a change of at
 * least CLOCK_CHANGE_NOTIFIED_MS, not for every correction of a few
 * milliseconds. */
#define CLOCK_CHANGE_NOTIFIED_MS 2000

static void on_clock_moved(int64_t delta_ms)
{
    /* The date and the next midnight may change. A jump of at least
     * CLOCK_CHANGE_NOTIFIED_MS is a clock that was set (by hand, or by the network
     * when automatic time was turned on) and is shown at once; a smaller correction
     * waits for the panel's refresh pace like any data. */
    if (delta_ms >= CLOCK_CHANGE_NOTIFIED_MS || delta_ms <= -CLOCK_CHANGE_NOTIFIED_MS) {
        status_check_set();
        app_host_notify_time_changed();
    } else {
        status_check();
    }
}

/* Runs in the Wi-Fi task whenever the connection comes or goes. */
static void on_wifi_changed(void)
{
    if (wifi_is_online()) {
        /* The clock was asked before there was a network to answer. */
        net_time_sync_now();
        poller_network_is_back();
        static uint32_t notified_generation;
        wifi_status_t   status;
        wifi_get_status(&status);
        if (status.connection_generation != notified_generation) {
            notified_generation = status.connection_generation;
            app_host_notify_network_up();
        }
    } else {
        poller_network_is_down();
    }
    status_check();
}

/* Runs in the buttons task: only hands the press over to the host. */
static void on_button_event(uint8_t index, btn_event_t event)
{
    static const event_press_t PRESS_OF[] = {
        [BTN_DOWN] = EVENT_PRESS_DOWN,
        [BTN_UP] = EVENT_PRESS_UP,
        [BTN_SHORT] = EVENT_PRESS_SHORT,
        [BTN_LONG] = EVENT_PRESS_LONG,
    };
    events_post_button(index, PRESS_OF[event]);
}

/* The panel policy in the form the display service takes. */
static refresh_policy_cfg_t refresh_policy_of(const appconf_t *c)
{
    refresh_policy_cfg_t policy = {
        .min_data_ms = c->refresh_min_data_s * 1000u,
        .min_button_ms = c->refresh_min_button_ms,
        /* "Never" is a count no row of partial refreshes reaches. */
        .full_every = c->refresh_full_every == APPCONF_REFRESH_FULL_NEVER ? INT_MAX : c->refresh_full_every,
        .keepalive_ms = c->refresh_keepalive_h * 3600u * 1000u,
        .full_is_fast = c->refresh_fast != 0,
    };
    return policy;
}

/* What the components under the host take from the settings, which they know
 * nothing of: the panel's policy, the clock's zone and source. */
static void follow_panel(const appconf_t *before, const appconf_t *now)
{
    (void)before;
    refresh_policy_cfg_t policy = refresh_policy_of(now);
    display_set_policy(&policy);
}

static void follow_services(const appconf_t *before, const appconf_t *now)
{
    if (before->log_level != now->log_level || before->log_enabled != now->log_enabled) {
        esp_log_level_set("*", (esp_log_level_t)(now->log_enabled ? now->log_level : APPCONF_LOG_NONE));
    }
    if (strcmp(before->tz, now->tz) != 0) {
        net_time_set_zone(now->tz);
    }
    if (before->time_auto != now->time_auto) {
        net_time_set_automatic(now->time_auto != 0);
    }
}

_Static_assert(ESP_RST_BROWNOUT == LOW_BATTERY_BROWNOUT_RESET,
               "the brownout reset as low_battery.h knows it");

/* After a brownout reset the battery ran empty (low_battery.h): the notice goes on the panel,
 * where it stays when the battery dies, and the start waits for a press, or for
 * LOW_BATTERY_WAIT_MS, before it starts the radio that would pull the supply down again. */
static void wait_out_low_battery(void)
{
    if (!low_battery_ran_empty(esp_reset_reason())) {
        return;
    }
    ESP_LOGW(TAG, "brownout reset: the battery ran empty");
    uint8_t *frame = malloc(DISPLAY_FRAME_SIZE);
    if (frame != NULL) {
        memset(frame, 0xFF, DISPLAY_FRAME_SIZE);
        gfx_t          surface;
        const notice_t notice = low_battery_notice();
        gfx_init(&surface, frame, DISPLAY_WIDTH, DISPLAY_HEIGHT);
        notice_draw(&surface, &notice);
        if (display_show(frame, REFRESH_FOR_SWITCH) == DISPLAY_DEFERRED) {
            vTaskDelay(pdMS_TO_TICKS(display_wait_ms(REFRESH_FOR_SWITCH)));
            display_show(frame, REFRESH_FOR_SWITCH);
        }
        display_rest();
        free(frame);
    }
    int64_t until_ms = esp_timer_get_time() / 1000 + LOW_BATTERY_WAIT_MS;
    event_t event;
    for (int64_t left_ms = LOW_BATTERY_WAIT_MS; left_ms > 0;
         left_ms = until_ms - esp_timer_get_time() / 1000) {
        if (events_wait(&event, (uint32_t)left_ms) && event.kind == EVENT_BUTTON &&
            (event.button.press == EVENT_PRESS_SHORT || event.button.press == EVENT_PRESS_LONG)) {
            break;
        }
    }
    /* The rest of the press goes too: the start begins with no input waiting. */
    while (events_wait(&event, 0)) {
    }
}

void app_main(void)
{
    log_capture_start();
    ESP_LOGI(TAG, "perINKpheral firmware %s (idf %s, built %s %s)", esp_app_get_description()->version,
             esp_get_idf_version(), __DATE__, __TIME__);

    crash_note_init();
    static char crash[CRASH_NOTE_TEXT_BYTES];
    if (crash_note_text(crash, sizeof crash)) {
        ESP_LOGW(TAG, "last panic: %s", crash);
    }
    reset_early_init();
    /* First of all: the heap will not be this whole again. */
    if (!m3_area_start()) {
        ESP_LOGE(TAG, "cannot reserve %u bytes for the application area; applications cannot start",
                 (unsigned)M3_AREA_BYTES);
    }

    settings_nvs_init();
    app_kv_start();
    board_init();

    uint8_t mac[APPCONF_MAC_BYTES];
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_STA));
    char device_id[APPCONF_DEVICE_ID_SIZE];
    appconf_device_id(mac, device_id);

    settings_start(device_id);
    /* The clock watcher first: settings watchers registered after it read the time in
     * the zone just set. */
    settings_watch(follow_services);
    static appconf_t settings; /* the settings at start: one-time startup configuration reads this copy */
    settings_read(&settings);
    const appconf_t *cfg = &settings;
    _Static_assert((int)APPCONF_LOG_INFO == (int)ESP_LOG_INFO && (int)APPCONF_LOG_WARN == (int)ESP_LOG_WARN &&
                       (int)APPCONF_LOG_ERROR == (int)ESP_LOG_ERROR &&
                       (int)APPCONF_LOG_NONE == (int)ESP_LOG_NONE,
                   "log levels must match ESP-IDF");
    esp_log_level_set("*", (esp_log_level_t)(cfg->log_enabled ? cfg->log_level : APPCONF_LOG_NONE));
    ESP_LOGI(TAG, "device %s: name \"%s\", hostname %s.local", device_id, cfg->device_name, cfg->hostname);

    /* The screen and the buttons come first: the device works without a network. */
    events_start();
    host_deadlines_start();
    const refresh_policy_cfg_t refresh_policy = refresh_policy_of(cfg);
    display_start(&refresh_policy);
    settings_watch(follow_panel);
    app_host_start(cfg);
    gfx_font_use((gfx_family_t)cfg->font);
    words_use(cfg->language);
    buttons_start(on_button_event);
    wait_out_low_battery();
    sysinfo_start(cfg->device_name);
    storage_start();
    app_code_start();
    glyphs_start();
    app_install_start();

    wifi_config_in_t wifi = {
        .ssid = cfg->wifi_ssid,
        .password = cfg->wifi_password,
        .is_off = cfg->wifi_off != 0,
        .hostname = cfg->hostname,
        .access_point_name = cfg->device_name,
        .on_change = on_wifi_changed,
    };
    status_start();
    wifi_start(&wifi);
    s_name_lock = xSemaphoreCreateMutex();
    configASSERT(s_name_lock != NULL);
    memory_start();
    power_on_reachable(announce_name);
    power_start((power_mode_t)cfg->power_saving);
    net_time_on_change(on_clock_moved);
    net_time_start(cfg->ntp_server, cfg->tz, cfg->time_auto != 0);
    /* An image installed over the network has to prove that the network still works
     * before it is kept. */
    ota_start(cfg->wifi_ssid[0] != '\0');
    web_server_start();
    app_update_start();
#ifdef CONFIG_APP_DEV_CONSOLE
    devconsole_start();
#endif

    host_run();
}
