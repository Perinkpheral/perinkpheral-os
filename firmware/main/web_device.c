/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * The device's own routes: status, log, settings, Wi-Fi, time and clock,
 * restart and factory reset. What cannot be taken back asks on the device
 * first.
 */
#include "web_device.h"
#include "web_server.h"

#include <string.h>
#include <strings.h>

#include "json_tree.h"
#include "esp_heap_caps.h"
#include "esp_app_desc.h"
#include "esp_http_server.h"
#include "driver/usb_serial_jtag.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"

#include <time.h>

#include "devtools.h"
#include "log_capture.h"
#include "net_time.h"
#include "app_system.h"
#include "app_abi.h"
#include "host_api.h"
#include "events.h"
#include "gfx_icons.h"
#include "glyphs.h"
#include "host.h"
#include "m3_area.h"
#include "ota.h"
#include "image_layout.h"
#include "poller.h"
#include "power.h"
#include "reset.h"
#include "menu_order.h"
#include "settings.h"
#include "storage.h"
#include "web_apps.h"
#include "web_device.h"
#include "web_ota.h"
#include "web_screen.h"
#include "web_settings_json.h"
#include "status.h"
#include "wifi.h"
#include "units.h"
#include <stdlib.h>
#include "words.h"
#include <inttypes.h>
#include "crash_note.h"
#include "memory.h"
#include "web_util.h"

static const char *TAG = "web";

#define SETTINGS_BODY_MAX   512
#define VALIDATION_TEXT_MAX 128
#define LOCAL_TIME_MAX      24

/* A settings change confirmed on the device first: the question's first line, its
 * second line with a %s for the value the request names in `named_by`, the icon and
 * the action label. */
typedef struct confirmation {
    const char *first;
    const char *second_format;
    int         icon;
    const char *action;
    const char *named_by;
    /* Used when the request names nothing: an empty network is not joined. */
    const struct confirmation *unnamed;
} confirmation_t;

#define QUESTION_MAX 47

static const char *phase_name(wifi_phase_t phase)
{
    switch (phase) {
    case WIFI_PHASE_SETUP:
        return "setup";
    case WIFI_PHASE_CONNECTING:
        return "connecting";
    case WIFI_PHASE_ONLINE:
        return "online";
    case WIFI_PHASE_RESCUE:
        return "rescue";
    case WIFI_PHASE_OFF:
        return "off";
    }
    return "?";
}

static esp_err_t handle_status(httpd_req_t *request)
{
    wifi_status_t wifi;
    wifi_get_status(&wifi);
    const esp_partition_t *running = esp_ota_get_running_partition();
    appconf_t              settings;
    settings_read(&settings);

    json_t *json = json_new_object();
    json_add_string(json, "name", settings.device_name);
    json_add_string(json, "firmware", esp_app_get_description()->version);
    char           image_id[65];
    const uint8_t *image_hash = esp_app_get_description()->app_elf_sha256;
    for (size_t index = 0; index < 32; index++) {
        snprintf(image_id + index * 2, 3, "%02x", image_hash[index]);
    }
    json_add_string(json, "image_id", image_id);
    json_add_string(json, "mode", "application");
    json_add_number(json, "ota_protocol", 1);
    json_add_number(json, "partition_table", image_layout_partition_table());
    json_t *abis = json_new_array();
    for (unsigned i = 0; i < sizeof APP_SUPPORTED_ABIS / sizeof APP_SUPPORTED_ABIS[0]; i++) {
        json_array_add(abis, json_new_number(APP_SUPPORTED_ABIS[i]));
    }
    json_add_item(json, "supported_abis", abis);
    json_add_string(json, "slot", running != NULL ? running->label : "?");
    json_add_bool(json, "on_probation", ota_is_on_probation());
#ifdef CONFIG_APP_DEV_CONSOLE
    /* The page shows Control only when set, and does not request screens a release lacks. */
    json_add_bool(json, "dev_tools", true);
#endif
    json_add_string(json, "wifi", phase_name(wifi.phase));
    json_add_string(json, "ssid", wifi.ssid);
    json_add_string(json, "address", wifi.address);
    int rssi;
    if (wifi_signal(&rssi)) {
        json_add_number(json, "rssi", rssi);
    }
    json_add_string(json, "tz", settings.tz);
    if (net_time_is_known()) {
        char      local_time[LOCAL_TIME_MAX];
        time_t    now = (time_t)net_time_now();
        struct tm local;
        localtime_r(&now, &local);
        /* In the device's language, formatted as the header does: "Tue 17 Nov". */
        snprintf(local_time, sizeof local_time, "%s %d %s %02d:%02d", word(WORD_SUN + local.tm_wday),
                 local.tm_mday, word(WORD_JAN + local.tm_mon), local.tm_hour, local.tm_min);
        json_add_string(json, "time", local_time);
    }
    json_add_string(json, "hostname", settings.hostname);
    json_add_string(json, "idf", esp_app_get_description()->idf_ver);
    json_add_string(json, "built", esp_app_get_description()->date);
    json_add_number(json, "uptime_s", (int64_t)(esp_timer_get_time() / US_PER_SECOND));
    json_add_number(json, "free_memory", esp_get_free_heap_size());
    json_add_number(json, "least_free_memory", esp_get_minimum_free_heap_size());
    /* esp_reset_reason_t value: 1 power-on, 3 software restart, 4 fault, 5-7 watchdog, 9
     * brownout. */
    json_add_number(json, "reset_reason", esp_reset_reason());
    static char crash[CRASH_NOTE_TEXT_BYTES];
    if (crash_note_text(crash, sizeof crash)) {
        json_add_string(json, "last_panic", crash);
    }
    /* Peak use of the application area by the loaded application. */
    json_add_number(json, "app_area_used", (int64_t)m3_area_most_used());
    json_add_number(json, "app_area", M3_AREA_BYTES);
    json_add_bool(json, "app_area_available", m3_area_available());
    json_add_bool(json, "storage_ok", storage_is_mounted());
    size_t storage_used = 0, storage_total = 0;
    storage_usage(&storage_used, &storage_total);
    json_add_number(json, "storage_used", (int64_t)storage_used);
    json_add_number(json, "storage_total", (int64_t)storage_total);
    json_add_number(json, "largest_free_block", heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT));
    json_add_bool(json, "usb_host", usb_serial_jtag_is_connected());
    memory_counts_t memory;
    memory_read(&memory);
    json_add_number(json, "memory_refusals", memory.refusals);
    json_add_number(json, "failed_allocations", memory.failed_allocations);
    return web_send_json(request, "200 OK", json);
}

#define LOG_QUERY_MAX 48 /* "since=" and a number */

static esp_err_t handle_log(httpd_req_t *request)
{
    char *log = malloc(LOG_CAPTURE_BYTES + 1);
    if (log == NULL) {
        return httpd_resp_send_500(request);
    }
    uint32_t end = 0;
    size_t   length = log_capture_read(log, LOG_CAPTURE_BYTES + 1, &end);
    /* "?since=<end of the last answer>" returns only newer lines, so the log can be
     * followed without rereading it. Lines already overwritten are missing. */
    char   query[LOG_QUERY_MAX], since_text[INT32_TEXT_BYTES];
    size_t skipped = 0;
    if (httpd_req_get_url_query_str(request, query, sizeof query) == ESP_OK &&
        httpd_query_key_value(query, "since", since_text, sizeof since_text) == ESP_OK) {
        uint32_t since = (uint32_t)strtoul(since_text, NULL, 10);
        uint32_t fresh = end - since; /* the counter wraps, and so does this subtraction */
        skipped = fresh < length ? length - fresh : 0;
    }
    char end_text[INT32_TEXT_BYTES];
    snprintf(end_text, sizeof end_text, "%" PRIu32, end);
    httpd_resp_set_hdr(request, "X-Log-End", end_text);
    /* Identifies the boot: a position alone cannot detect a restart that has already
     * written more than the reader had read. Drawn once per boot. */
    static char boot_text[INT32_TEXT_BYTES];
    if (boot_text[0] == '\0') {
        snprintf(boot_text, sizeof boot_text, "%" PRIu32, esp_random() | 1);
    }
    httpd_resp_set_hdr(request, "X-Log-Boot", boot_text);
    httpd_resp_set_type(request, "text/plain; charset=utf-8");
    esp_err_t err = httpd_resp_send(request, log + skipped, (ssize_t)(length - skipped));
    free(log);
    return err;
}

/* Returns false when the field exists and is not a string that fits. A missing field
 * leaves the value unchanged. */
static bool read_string(const json_t *json, const char *field, char *value, size_t value_size)
{
    const json_t *item = json_get(json, field);
    if (item == NULL) {
        return true;
    }
    if (!json_is_string(item) || strlen(item->text) >= value_size) {
        return false;
    }
    strcpy(value, item->text);
    return true;
}

/* Settings changes: the settings belong to the main event loop. A handler reads the
 * request and has the main event loop apply the change, which waits for the panel if it
 * is busy. */

/* Copies the request's values into `wanted`; false when a field does not fit. */
typedef bool (*settings_edit_fn)(const json_t *json, appconf_t *wanted);

typedef struct {
    const json_t      *json;
    settings_edit_fn   edit;
    bool               fits;
    settings_outcome_t outcome;
    bool               needs_restart;
    char               problem[VALIDATION_TEXT_MAX];
} settings_command_t;

/* Main event loop: the change is applied to the current settings, so two changes never
 * undo each other. */
static void change_settings(void *argument)
{
    settings_command_t *command = argument;
    appconf_t           wanted;
    settings_read(&wanted);
    command->fits = command->edit(command->json, &wanted);
    if (command->fits) {
        command->outcome = settings_change(&wanted, command->problem, sizeof command->problem,
                                           &command->needs_restart);
    }
}

/* Reads the body, applies the settings change with `edit` and answers the page.
 * `restarts`: the change requires a restart. */
static esp_err_t change_settings_as_asked(httpd_req_t *request, settings_edit_fn edit, bool restarts,
                                          const confirmation_t *confirmation)
{
    char body[SETTINGS_BODY_MAX];
    if (!web_read_body(request, body, sizeof body)) {
        return web_send_error(request, "Invalid request.");
    }
    json_t *json = json_parse(body);
    if (json == NULL) {
        return web_send_error(request, "Invalid request.");
    }
    if (confirmation != NULL) {
        /* The request names the value being confirmed. */
        const json_t *named = json_get(json, confirmation->named_by);
        if (confirmation->unnamed != NULL) {
            /* The on-device question names a network: a request without an "ssid" string (a
             * network to join, or an empty name to remove the saved one) is invalid. */
            if (!json_is_string(named)) {
                json_free(json);
                return web_send_error(request, "Invalid request.");
            }
            if (named->text[0] == '\0') {
                confirmation = confirmation->unnamed;
            }
        }
        char second[QUESTION_MAX + 1];
        snprintf(second, sizeof second, confirmation->second_format,
                 json_is_string(named) ? named->text : "");
        if (!web_server_is_confirmed_on_device(request, confirmation->first, second, confirmation->icon,
                                               confirmation->action)) {
            json_free(json);
            return ESP_OK;
        }
    }
    settings_command_t command = { .json = json, .edit = edit };
    bool               is_asked = events_call(change_settings, &command);
    json_free(json);
    if (!is_asked) {
        return web_send_failure(request, WEB_STATUS_BUSY, "Device busy.");
    }
    if (!command.fits) {
        return web_send_error(request, "Invalid value.");
    }
    if (command.outcome == SETTINGS_INVALID) {
        return web_send_error(request, command.problem);
    }
    if (command.outcome == SETTINGS_NOT_STORED) {
        return web_send_failure(request, WEB_STATUS_STORAGE, "Storage error.");
    }
    if (restarts) {
        ESP_LOGW(TAG, "settings changed, restarting");
        esp_err_t result = web_send_ok(request, "Saved. Restarting.");
        host_stop_soon(HOST_STOP_RESTART);
        return result;
    }
    return web_send_ok(request, command.needs_restart ? "Saved. Restart to apply." : "Saved.");
}

static bool edit_network(const json_t *json, appconf_t *wanted)
{
    bool had_network = wanted->wifi_ssid[0] != '\0';
    bool fits = read_string(json, "ssid", wanted->wifi_ssid, sizeof wanted->wifi_ssid) &&
                read_string(json, "password", wanted->wifi_password, sizeof wanted->wifi_password) &&
                read_string(json, "tz", wanted->tz, sizeof wanted->tz) &&
                (json_get(json, "tz_city") == NULL ||
                 read_string(json, "tz_city", wanted->tz_city, sizeof wanted->tz_city));
    /* An empty name removes the saved network, as the Settings application does. */
    appconf_follow_network(had_network, wanted);
    return fits;
}

static esp_err_t handle_wifi(httpd_req_t *request)
{
    /* An empty name removes the saved network and turns Wi-Fi off: the question asks for
     * that, not for joining an empty name. */
    const confirmation_t FORGOTTEN = {
        word(WORD_FORGET), word(WORD_FORGET_NETWORK), GFX_ICON_NO_SIGNAL, word(WORD_FORGET), "ssid", NULL
    };
    const confirmation_t ASKED = { word(WORD_JOIN), "%s?",  GFX_ICON_SIGNAL,
                                   word(WORD_JOIN), "ssid", &FORGOTTEN };
    return change_settings_as_asked(request, edit_network, true, &ASKED);
}

static esp_err_t handle_wifi_scan(httpd_req_t *request)
{
    wifi_network_t networks[WIFI_SCAN_NETWORKS_MAX];
    uint16_t       count = 0;
    power_hold_radio();
    wifi_scan_result_t scanned = wifi_scan_networks(networks, WIFI_SCAN_NETWORKS_MAX, &count);
    power_release_radio();
    if (scanned != WIFI_SCAN_OK) {
        return web_send_failure(request, WEB_STATUS_BUSY,
                                scanned == WIFI_SCAN_BUSY ? "Wi-Fi is busy. Try again shortly."
                                                          : "Could not scan networks. Try again.");
    }
    json_t *json = json_new_object();
    json_t *found = json_new_array();
    for (uint16_t index = 0; index < count; index++) {
        json_t *network = json_new_object();
        json_add_string(network, "ssid", networks[index].ssid);
        json_add_number(network, "rssi", networks[index].rssi);
        json_add_bool(network, "secured", networks[index].secured);
        json_array_add(found, network);
    }
    json_add_item(json, "networks", found);
    return web_send_json(request, "200 OK", json);
}

/* The time zone applies at once: the header and applications read local time on each
 * draw. */
static bool edit_time_zone(const json_t *json, appconf_t *wanted)
{
    /* The city the zone was chosen by is cleared with it; none for a custom zone. */
    wanted->tz_city[0] = '\0';
    return json_get(json, "tz") != NULL && read_string(json, "tz", wanted->tz, sizeof wanted->tz) &&
           (json_get(json, "tz_city") == NULL ||
            read_string(json, "tz_city", wanted->tz_city, sizeof wanted->tz_city));
}

static esp_err_t handle_time(httpd_req_t *request)
{
    return change_settings_as_asked(request, edit_time_zone, false, NULL);
}

/* Sets the clock by hand, as the Settings application does; main event loop. Network
 * time overrides it while "time_auto" is on. */
typedef struct {
    int64_t unix_seconds;
    bool    is_set;
} clock_command_t;

static void set_clock(void *argument)
{
    clock_command_t *command = argument;
    command->is_set = app_system_time_set(command->unix_seconds) == HOST_OK;
}

/* Accepted range for a hand-set clock: 2020 to 2100. */
#define CLOCK_LEAST_S 1577836800LL
#define CLOCK_MOST_S  4102444800LL

static esp_err_t handle_clock(httpd_req_t *request)
{
    char body[SETTINGS_BODY_MAX];
    if (!web_read_body(request, body, sizeof body)) {
        return web_send_error(request, "Invalid request.");
    }
    json_t         *json = json_parse(body);
    const json_t   *unix_seconds = json_get(json, "unix");
    clock_command_t command = { 0 };
    bool            is_valid = json_is_number(unix_seconds) && unix_seconds->is_whole &&
                               unix_seconds->number >= CLOCK_LEAST_S && unix_seconds->number < CLOCK_MOST_S;
    if (is_valid) {
        command.unix_seconds = unix_seconds->number;
    }
    json_free(json);
    if (!is_valid) {
        return web_send_error(request, "Invalid value.");
    }
    /* While network time is used, the network sets the clock. */
    appconf_t settings;
    settings_read(&settings);
    if (settings.time_auto) {
        return web_send_error(request, "Time is set automatically.");
    }
    if (!events_call(set_clock, &command)) {
        return web_send_failure(request, WEB_STATUS_BUSY, "Device busy.");
    }
    return command.is_set ? web_send_ok(request, "Saved.") : web_send_error(request, "Invalid value.");
}

static esp_err_t handle_settings(httpd_req_t *request)
{
    appconf_t settings;
    settings_read(&settings);
    char *order = malloc(MENU_ORDER_MAX);
    if (order == NULL) {
        return web_send_failure(request, WEB_STATUS_BUSY, "Not enough memory.");
    }
    settings_load_menu_order(order, MENU_ORDER_MAX);
    json_t *json = web_settings_json(&settings, order);
    free(order);
    if (json == NULL) {
        return web_send_failure(request, WEB_STATUS_BUSY, "Not enough memory.");
    }
    return web_send_json(request, "200 OK", json);
}

/* Converts a setting from the page to store text: a flag is a boolean, a number an
 * integer, a text a string. Returns false for anything else. */
static bool value_of(const appconf_field_t *field, const json_t *item, char *text, size_t size)
{
    switch (field->kind) {
    case APPCONF_FLAG:
        if (!json_is_bool(item)) {
            return false;
        }
        snprintf(text, size, "%d", json_is_true(item) ? 1 : 0);
        return true;
    case APPCONF_NUMBER:
        if (!json_is_number(item) || !item->is_whole) {
            return false;
        }
        snprintf(text, size, "%lld", (long long)item->number);
        return true;
    case APPCONF_TEXT:
        if (!json_is_string(item) || strlen(item->text) >= size) {
            return false;
        }
        strcpy(text, item->text);
        return true;
    }
    return false;
}

/* Reads every setting the page sent by the keys it reads them with. The network is set
 * separately; unknown keys are ignored. */
static bool edit_settings(const json_t *json, appconf_t *wanted)
{
    int                    count;
    const appconf_field_t *fields = appconf_fields(&count);
    for (int i = 0; i < count; i++) {
        const json_t *item = json_get(json, fields[i].key);
        if (item == NULL || (fields[i].flags & APPCONF_OWN_WAY) != 0) {
            continue;
        }
        char text[APPCONF_VALUE_MAX];
        if (!value_of(&fields[i], item, text, sizeof text) || !appconf_put(wanted, &fields[i], text)) {
            return false;
        }
    }
    return true;
}

static esp_err_t handle_set_settings(httpd_req_t *request)
{
    return change_settings_as_asked(request, edit_settings, false, NULL);
}

static esp_err_t handle_restart(httpd_req_t *request)
{
    ESP_LOGW(TAG, "restart asked for");
    esp_err_t result = web_send_ok(request, "Restarting.");
    host_stop_soon(HOST_STOP_RESTART);
    return result;
}

/* Factory reset: settings and application stores are erased at the next start, and
 * without a network the device comes back with its setup access point. */
static esp_err_t handle_reset(httpd_req_t *request)
{
    if (!web_server_is_confirmed_on_device(request, word(WORD_FACTORY), word(WORD_FACTORY_RESET),
                                           GFX_ICON_WARNING, word(WORD_RESET))) {
        return ESP_OK;
    }
    ESP_LOGW(TAG, "factory reset asked for, restarting");
    esp_err_t result = web_send_ok(request, "Reset. Restarting.");
    host_stop_soon(HOST_STOP_FACTORY_RESET);
    return result;
}

const web_route_t WEB_DEVICE_ROUTES[] = {
    { "/api/status", HTTP_GET, handle_status, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_AT_ONCE },
    { "/api/log", HTTP_GET, handle_log, MEMORY_FOR_A_PAGE, WEB_OWN_PAGE, WEB_AT_ONCE },
    { "/api/wifi", HTTP_POST, handle_wifi, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_WAITS },
    { "/api/wifi/scan", HTTP_POST, handle_wifi_scan, MEMORY_FOR_A_PAGE, WEB_OWN_PAGE, WEB_WAITS },
    { "/api/time", HTTP_POST, handle_time, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_AT_ONCE },
    { "/api/clock", HTTP_POST, handle_clock, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_AT_ONCE },
    { "/api/reset", HTTP_POST, handle_reset, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_WAITS },
    { "/api/restart", HTTP_POST, handle_restart, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_AT_ONCE },
    { "/api/settings", HTTP_GET, handle_settings, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_AT_ONCE },
    { "/api/settings", HTTP_POST, handle_set_settings, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_AT_ONCE },
};
const size_t WEB_DEVICE_ROUTE_COUNT = WEB_ROUTE_COUNT(WEB_DEVICE_ROUTES);
