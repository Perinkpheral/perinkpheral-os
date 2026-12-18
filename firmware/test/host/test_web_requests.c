/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * Target 4: dispatch by URI/method through both real route tables. Real JSON,
 * body/query helpers, settings validation/serialization and application setting
 * saves; an in-memory NVS and explicit service boundaries replace hardware.
 * Assertions name the public contract, never a private invocation count.
 */
/* POSIX declarations for the process-local time-zone fixture. */
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "tinytest.h"
#include "nvs_fake.h"
#include "web_server.h"
#include "storage.h"
#include "http_fake_headers.h"

static void *request_malloc(size_t size);
static void *request_calloc(size_t count, size_t size);
static void  request_free(void *pointer);

#define malloc          request_malloc
#define calloc          request_calloc
#define free            request_free
#define TAG             apps_tag
#define handle_settings handle_app_settings
#include "../../main/web_apps.c"
#undef handle_settings
#undef TAG
#undef SETTINGS_BODY_MAX
#define TAG device_tag
#include "../../main/web_device.c"
#undef TAG
#include "../../main/web_util.c"
#define TAG server_tag
#include "../../main/web_server.c"
#undef TAG
#undef malloc
#undef calloc
#undef free

/* Include the same JSON implementation used by linked settings/manifest
 * services, so their allocations can fail too. Only the selected allocation
 * fails: error responses can still allocate after the simulated pressure. */
static int      json_fail_after = -1;
static bool     json_allocation_failed;
static unsigned json_allocations;
static bool     json_fault_active;
static bool     json_refuses(void)
{
    if (!json_fault_active) {
        return false;
    }
    json_allocations++;
    if (json_fail_after == 0) {
        json_fail_after = -1;
        json_allocation_failed = true;
        errno = ENOMEM;
        return true;
    }
    if (json_fail_after > 0) {
        json_fail_after--;
    }
    return false;
}
static void *json_malloc(size_t size)
{
    return json_refuses() ? NULL : malloc(size);
}
static void *json_calloc(size_t count, size_t size)
{
    return json_refuses() ? NULL : calloc(count, size);
}
static void *json_realloc(void *pointer, size_t size)
{
    return json_refuses() ? NULL : realloc(pointer, size);
}
#define malloc      json_malloc
#define calloc      json_calloc
#define realloc     json_realloc
#define read_string json_read_string
#include "../../components/appstore/json_tree.c"
#undef malloc
#undef calloc
#undef realloc
#undef read_string

/* Keep the real settings and KV services. stat() sees the simulated application
 * filesystem, so orphan reclamation never looks at /apps on the host machine. */
static esp_err_t request_get_blob(nvs_handle_t handle, const char *key, void *value, size_t *length);
#define nvs_get_blob request_get_blob
static int store_stat(const char *path, struct stat *info);
#define stat(path, info) store_stat(path, info)
#define TAG              kv_tag
#include "../../main/app_kv.c"
#undef TAG
#undef stat
#undef nvs_get_blob

#include "web_request_stubs/services.h"

/* The route table keeps the page and portal handlers referenced, so a linker that only drops
 * unreferenced sections (GNU ld with --gc-sections) needs these; no case reaches them. */
const char index_html_gz_start_stub[] asm("_binary_index_html_gz_start") = "";
const char index_html_gz_end_stub[] asm("_binary_index_html_gz_end") = "";
bool       wifi_phase_has_access_point(wifi_phase_t phase)
{
    (void)phase;
    return false;
}
bool captive_portal_redirect(bool access_point, const char *host, const char *path,
                             const char *station_address, const char *hostname)
{
    (void)access_point;
    (void)host;
    (void)path;
    (void)station_address;
    (void)hostname;
    return false;
}

static const web_route_t *route_for(const char *uri, httpd_method_t method)
{
    for (size_t i = 0; i < WEB_DEVICE_ROUTE_COUNT; i++) {
        if (WEB_DEVICE_ROUTES[i].method == method && strcmp(WEB_DEVICE_ROUTES[i].uri, uri) == 0) {
            device_covered[i] = true;
            return &WEB_DEVICE_ROUTES[i];
        }
    }
    for (size_t i = 0; i < WEB_APPS_ROUTE_COUNT; i++) {
        if (WEB_APPS_ROUTES[i].method == method && strcmp(WEB_APPS_ROUTES[i].uri, uri) == 0) {
            apps_covered[i] = true;
            return &WEB_APPS_ROUTES[i];
        }
    }
    assert(false);
    return NULL;
}

static esp_err_t request_bytes(const char *uri, httpd_method_t method, const char *query, const void *body,
                               size_t length)
{
    const web_route_t *route = route_for(uri, method);
    response = (response_t){ .headers.capacity = 8 };
    strcpy(response.status, "200 OK");
    strcpy(response.type, "text/html");
    input = body;
    input_size = length;
    input_at = 0;
    input_query = query;
    active_request = (httpd_req_t){
        .handle = &response, .method = method, .uri = uri, .content_len = length, .user_ctx = (void *)route
    };
    request_active = true;
    json_fault_active = true;
    bool waiting_before = atomic_load(&s_is_waiting);
    async_started = async_completed = false;
    completed_result = ESP_OK;
    esp_err_t result = answer_route(&active_request);
    if (worker_action != NULL) {
        void (*action)(void *) = worker_action;
        void *argument = worker_argument;
        worker_action = NULL;
        on_worker = true;
        action(argument);
        on_worker = false;
        result = completed_result;
    }
    CHECK(!async_started || async_completed);
    CHECK(atomic_load(&s_is_waiting) == waiting_before);
    request_active = false;
    json_fault_active = false;
    /* web_util.h transfers JSON ownership; app_install.h allows one writer;
     * power.h radio holds must be released; NVS handles belong to their opener. */
    CHECK(allocations_live == 0 && certificate_owned == NULL);
    CHECK(!writer_held && radio_holds == 0 && !on_host);
    CHECK(nvs_fake_open_handles() == 0);
    return result;
}

static void request(const char *uri, httpd_method_t method, const char *query, const char *body)
{
    esp_err_t result = request_bytes(uri, method, query, body, body != NULL ? strlen(body) : 0);
    /* web_util.h: a completed, successfully sent answer returns ESP_OK. */
    CHECK(result == ESP_OK && response.complete);
    /* OpenAPI introduction and Text response: framework failures use HTML,
     * protected requests may be refused before JSON, logs are plain text. */
    if (strcmp(response.body, "Forbidden.") == 0) {
        CHECK(strcmp(response.type, "application/json") != 0);
    } else if (strcmp(uri, "/api/log") == 0 && strcmp(response.status, "200 OK") == 0) {
        CHECK(strncmp(response.type, "text/plain", 10) == 0 &&
              (response.type[10] == '\0' || response.type[10] == ';'));
    } else if (strcmp(response.status, "500 Internal Server Error") == 0 &&
               strcmp(response.body, "Internal Server Error") == 0) {
        CHECK_STR(response.type, "text/html");
    } else {
        CHECK_STR(response.type, "application/json");
    }
}

static const char *json_string_value(const json_t *value)
{
    return json_is_string(value) ? value->text : "<missing or non-string>";
}

/* OpenAPI describes fields, types and values; objects are extensible unless
 * additionalProperties is false. Array length and order remain significant. */
static void check_local_time(const json_t *value)
{
    /* OpenAPI Status.time and specification.md Wi-Fi: human-readable local
     * time. Check its clock components, leaving date wording and delimiters
     * unconstrained. Fixture: 13:47 UTC + 05:45 = 19:32 local. */
    CHECK(json_is_string(value));
    const char *at = json_string_value(value);
    bool        found = false;
    while (*at != '\0') {
        if (*at >= '0' && *at <= '9') {
            char *end;
            long  hour = strtol(at, &end, 10);
            at = end;
            while (*at != '\0' && (*at < '0' || *at > '9')) {
                at++;
            }
            if (hour == 19 && *at != '\0' && strtol(at, NULL, 10) == 32) {
                found = true;
            }
        } else {
            at++;
        }
    }
    CHECK(found);
}

static void same_json(const json_t *actual, const json_t *expected)
{
    CHECK(actual != NULL && expected != NULL);
    if (actual == NULL || expected == NULL) {
        return;
    }
    CHECK(actual->type == expected->type);
    if (actual->type != expected->type) {
        return;
    }
    if (json_is_object(expected) || json_is_array(expected)) {
        if (json_is_array(expected)) {
            CHECK(json_count(actual) == json_count(expected));
        }
        const json_t *item;
        int           index = 0;
        json_for_each(item, expected)
        {
            same_json(json_is_object(expected) ? json_get(actual, item->name) : json_at(actual, index), item);
            index++;
        }
    } else if (json_is_string(expected)) {
        CHECK_STR(actual->text, expected->text);
    } else if (json_is_number(expected)) {
        CHECK(actual->is_whole == expected->is_whole && actual->number == expected->number);
    }
}

static void json_literal(const json_t *actual, const char *expected_text)
{
    json_t *expected = json_parse(expected_text);
    assert(expected != NULL);
    same_json(actual, expected);
    json_free(expected);
}

static json_t *response_tree(const char *status)
{
    /* docs/api/openapi.yaml: ordinary routes use the named HTTP status and JSON. */
    CHECK_STR(response.status, status);
    CHECK_STR(response.type, "application/json");
    json_t *json = json_parse(response.body);
    CHECK(json != NULL);
    return json;
}

static void message(const char *status, const char *field, const char *text)
{
    json_t       *json = response_tree(status);
    const json_t *value = json_get(json, field);
    /* web_util.h and OpenAPI Ok/Error: one message under ok or error. */
    CHECK(json_is_object(json));
    CHECK(json_is_string(value) && strcmp(value->text, text) == 0);
    json_free(json);
}

static void saved(void)
{
    message("200 OK", "ok", "Saved.");
}

static void error(const char *status, const char *text)
{
    message(status, "error", text);
}

static void same_settings(const appconf_t *before)
{
    settings_start("a1b2");
    appconf_t current;
    settings_read(&current);
    int                    count;
    const appconf_field_t *fields = appconf_fields(&count);
    /* settings.h: saved settings survive restart. Compare values, not padding or
     * bytes beyond a string's terminator; hostname is derived (appconf.h). */
    for (int i = 0; i < count; i++) {
        if (fields[i].kind == APPCONF_TEXT) {
            CHECK_STR(appconf_text(&current, &fields[i]), appconf_text(before, &fields[i]));
        } else {
            CHECK(appconf_number(&current, &fields[i]) == appconf_number(before, &fields[i]));
        }
    }
}

static void unchanged(void)
{
    appconf_t current;
    settings_read(&current);
    /* OpenAPI refused requests leave the saved settings and application values alone.
     * NVS writes include erases, so zero also excludes transient destructive writes. */
    CHECK(memcmp(&baseline, &current, sizeof current) == 0);
    CHECK(nvs_fake_writes() == baseline_writes);
    CHECK(installed_count == 2 && stop_requested == -1 && clock_seconds == HOST_CLOCK_MIN);
    CHECK(!delivered[0] && !delivered[1] && !hurried[0] && !hurried[1]);
}

static void test_settings(void)
{
    reset_case();
    request("/api/settings", HTTP_GET, NULL, NULL);
    json_t *json = response_tree("200 OK");
    /* OpenAPI Settings; specification Web UI: non-secret fields and menu order. */
    CHECK_STR(json_get(json, "device_name")->text, baseline.device_name);
    CHECK(json_get(json, "wifi_password") == NULL);
    CHECK(json_is_array(json_get(json, "languages")));
    const json_t *order = json_get(json, "menu_order");
    CHECK(json_is_array(order) && json_count(order) == 2);
    CHECK(json_is_string(json_at(order, 0)) && strcmp(json_at(order, 0)->text, "beta") == 0);
    CHECK(json_is_string(json_at(order, 1)) && strcmp(json_at(order, 1)->text, "alpha") == 0);
    json_free(json);
    unchanged();

    static const struct {
        const char *body;
        const char *problem;
    } bad[] = {
        { "{", "Invalid request." },
        { "", "Invalid request." },
        { "{\"menu_idle_min\":\"7\"}", "Invalid value." },
        { "{\"menu_idle_min\":1.5}", "Invalid value." },
        { "{\"menu_idle_min\":0}", "Invalid value." },
        { "{\"menu_idle_min\":61}", "Invalid value." },
        { "{\"dither\":1}", "Invalid value." },
        { "{\"device_name\":false}", "Invalid value." },
        { "{\"device_name\":\"\"}", "Device name is empty." },
        { "{\"language\":\"xx\"}", "Unknown language." },
        { "{\"tz\":\"bad zone\"}", "Time zone must be a POSIX TZ string (max 47)." },
        { "{\"menu_idle_min\":7,\"font\":2}", "Invalid value." },
        { "{\"device_name\":\"123456789012345678901234567890123\"}", "Invalid value." },
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        reset_case();
        request("/api/settings", HTTP_POST, NULL, bad[i].body);
        /* OpenAPI /api/settings and Settings: types, whole-form validation, limits. */
        error("400 Bad Request", bad[i].problem);
        unchanged();
        same_settings(&baseline);
    }
    static const char *const good[] = {
        "{}",
        "{\"unknown\":7}",
        "{\"menu_idle_min\":1}",
        "{\"menu_idle_min\":60}",
        "{\"refresh_full_every\":255}",
        "{\"dither\":false,\"refresh_min_data_s\":10}",
        "{\"wifi_ssid\":\"ignored\",\"wifi_password\":\"ignored\",\"wifi_off\":true}",
    };
    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        reset_case();
        request("/api/settings", HTTP_POST, NULL, good[i]);
        /* OpenAPI Settings: every field optional, unknown/network fields ignored. */
        saved();
        appconf_t now;
        settings_read(&now);
        CHECK_STR(now.wifi_ssid, baseline.wifi_ssid);
        CHECK_STR(now.wifi_password, baseline.wifi_password);
        CHECK(now.wifi_off == baseline.wifi_off && stop_requested == -1);
        if (i == 2 || i == 3) {
            CHECK(now.menu_idle_min == (i == 2 ? 1 : 60));
        }
        if (i == 4) {
            CHECK(now.refresh_full_every == 255);
        }
        if (i == 5) {
            CHECK(!now.dither && now.refresh_min_data_s == 10);
        }
        same_settings(&now);
    }
    static const char *const restart[] = {
        "{\"device_name\":\"Desk\"}",
        "{\"ntp_server\":\"time.example\"}",
        "{\"language\":\"ru\"}",
    };
    for (size_t i = 0; i < sizeof restart / sizeof restart[0]; i++) {
        reset_case();
        request("/api/settings", HTTP_POST, NULL, restart[i]);
        /* OpenAPI Settings: these changes request, but do not perform, a restart. */
        message("200 OK", "ok", "Saved. Restart to apply.");
        appconf_t now;
        settings_read(&now);
        CHECK(stop_requested == -1);
        if (i == 0) {
            CHECK_STR(now.device_name, "Desk");
        }
        if (i == 1) {
            CHECK_STR(now.ntp_server, "time.example");
        }
        if (i == 2) {
            CHECK_STR(now.language, "ru");
        }
        same_settings(&now);
    }
}

static void test_setting_ranges(void)
{
    static const struct {
        const char *key;
        int         least, most;
    } numbers[] = {
        { "refresh_min_data_s", 10, 3600 },
        { "refresh_full_every", 0, 50 },
        { "refresh_keepalive_h", 1, 168 },
        { "font", 0, 1 },
        { "log_level", 1, 3 },
        { "power_saving", 0, 2 },
        { "menu_idle_min", 1, 60 },
        { "refresh_min_button_ms", 0, 10000 },
    };
    for (size_t i = 0; i < sizeof numbers / sizeof numbers[0]; i++) {
        int limits[] = { numbers[i].least - 1, numbers[i].least, numbers[i].most, numbers[i].most + 1 };
        for (size_t n = 0; n < sizeof limits / sizeof limits[0]; n++) {
            reset_case();
            char body[96];
            snprintf(body, sizeof body, "{\"%s\":%d}", numbers[i].key, limits[n]);
            request("/api/settings", HTTP_POST, NULL, body);
            /* OpenAPI Settings: declared numeric ranges, at both endpoints and one outside. */
            if (n == 0 || n == 3) {
                error("400 Bad Request", "Invalid value.");
                unchanged();
            } else {
                saved();
                appconf_t now;
                settings_read(&now);
                const appconf_field_t *field = appconf_field(numbers[i].key, strlen(numbers[i].key));
                CHECK(field != NULL && appconf_number(&now, field) == limits[n]);
                same_settings(&now);
            }
        }
    }
    static const struct {
        const char *key;
        size_t      maximum;
        bool        restart;
    } texts[] = {
        { "device_name", 32, true }, { "ntp_server", 64, true },   { "tz", 47, false },
        { "tz_city", 31, false },    { "default_app", 13, false },
    };
    for (size_t i = 0; i < sizeof texts / sizeof texts[0]; i++) {
        for (size_t extra = 0; extra < 2; extra++) {
            reset_case();
            char   value[66], body[128];
            size_t length = texts[i].maximum + extra;
            memset(value, 'a', length);
            value[length] = '\0';
            snprintf(body, sizeof body, "{\"%s\":\"%s\"}", texts[i].key, value);
            request("/api/settings", HTTP_POST, NULL, body);
            /* OpenAPI Settings: byte limits (TZ is checked lexically), not character counts. */
            if (extra) {
                error("400 Bad Request", "Invalid value.");
                unchanged();
            } else {
                message("200 OK", "ok", texts[i].restart ? "Saved. Restart to apply." : "Saved.");
                appconf_t now;
                settings_read(&now);
                CHECK_STR(appconf_text(&now, appconf_field(texts[i].key, strlen(texts[i].key))), value);
                same_settings(&now);
            }
        }
    }
}

static void test_wifi_time(void)
{
    static const struct {
        const char *uri, *body, *problem;
    } bad[] = {
        { "/api/wifi", "{", "Invalid request." },
        { "/api/wifi", "{}", "Invalid request." },
        { "/api/wifi", "{\"ssid\":3}", "Invalid request." },
        { "/api/wifi", "{\"ssid\":\"Typed network\",\"tz\":17}", "Invalid value." },
        { "/api/wifi", "{\"ssid\":\"Typed network\",\"tz_city\":false}", "Invalid value." },
        { "/api/wifi", "{\"ssid\":\"New\",\"password\":true}", "Invalid value." },
        { "/api/wifi", "{\"ssid\":\"123456789012345678901234567890123\"}", "Invalid value." },
        { "/api/wifi", "{\"ssid\":\"New\",\"password\":\"short\"}",
          "Wi-Fi password must be at least 8 characters." },
        { "/api/time", "{", "Invalid request." },
        { "/api/time", "{}", "Invalid value." },
        { "/api/time", "{\"tz\":7}", "Invalid value." },
        { "/api/time", "{\"tz\":\"UTC0\",\"tz_city\":false}", "Invalid value." },
        { "/api/time", "{\"tz\":\"bad zone\"}", "Time zone must be a POSIX TZ string (max 47)." },
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        reset_case();
        request(bad[i].uri, HTTP_POST, NULL, bad[i].body);
        /* OpenAPI /api/wifi and /api/time: required fields, types and validation. */
        error("400 Bad Request", bad[i].problem);
        unchanged();
        same_settings(&baseline);
    }
    reset_case();
    request("/api/wifi", HTTP_POST, NULL, "{\"ssid\":\"New\"}");
    /* OpenAPI /api/wifi: omitted optional fields retain old values; save then restart. */
    message("200 OK", "ok", "Saved. Restarting.");
    appconf_t now;
    settings_read(&now);
    CHECK_STR(now.wifi_ssid, "New");
    CHECK_STR(now.wifi_password, baseline.wifi_password);
    CHECK_STR(now.tz, baseline.tz);
    CHECK_STR(now.tz_city, baseline.tz_city);
    CHECK(stop_requested == HOST_STOP_RESTART && confirmed_before_change);
    same_settings(&now);
    reset_case();
    request("/api/wifi", HTTP_POST, NULL, "{\"ssid\":\"\",\"password\":\"\"}");
    /* specification Web UI and appconf.h: forgetting the network turns Wi-Fi off. */
    message("200 OK", "ok", "Saved. Restarting.");
    settings_read(&now);
    /* specification.md Wi-Fi off: ask Forget network?; the action is Forget. */
    CHECK_STR(question_first, "Forget");
    char question[192];
    snprintf(question, sizeof question, "%s %s", question_first, question_second);
    CHECK_STR(question, "Forget network?");
    CHECK_STR(question_action, "Forget");
    CHECK(now.wifi_off && now.wifi_ssid[0] == '\0' && now.wifi_password[0] == '\0');
    same_settings(&now);
    reset_case();
    request("/api/time", HTTP_POST, NULL, "{\"tz\":\"MSK-3\"}");
    /* OpenAPI /api/time: immediate zone change; absent city clears the old city. */
    saved();
    settings_read(&now);
    CHECK_STR(now.tz, "MSK-3");
    CHECK_STR(now.tz_city, "");
    CHECK(stop_requested == -1);
    same_settings(&now);
    reset_case();
    request("/api/time", HTTP_POST, NULL, "{\"tz\":\"MSK-3\",\"tz_city\":\"Moscow\"}");
    saved();
    settings_read(&now);
    CHECK_STR(now.tz_city, "Moscow");
}

static void test_wifi_boundaries(void)
{
    const size_t ssid_lengths[] = { 1, 32, 33 };
    const size_t password_lengths[] = { 0, 7, 8, 64, 65 };
    for (size_t i = 0; i < sizeof ssid_lengths / sizeof ssid_lengths[0]; i++) {
        for (size_t j = 0; j < sizeof password_lengths / sizeof password_lengths[0]; j++) {
            reset_case();
            char ssid[34], password[66], body[256];
            memset(ssid, 's', ssid_lengths[i]);
            ssid[ssid_lengths[i]] = '\0';
            memset(password, 'p', password_lengths[j]);
            password[password_lengths[j]] = '\0';
            snprintf(body, sizeof body,
                     "{\"ssid\":\"%s\",\"password\":\"%s\",\"tz\":\"MSK-3\",\"tz_city\":\"Moscow\"}", ssid,
                     password);
            request("/api/wifi", HTTP_POST, NULL, body);
            /* OpenAPI /api/wifi: SSID <=32, password empty or 8..64 bytes;
             * supplied tz and tz_city replace both saved fields. */
            if (ssid_lengths[i] > 32 || password_lengths[j] > 64 || password_lengths[j] == 7) {
                error("400 Bad Request", ssid_lengths[i] <= 32 && password_lengths[j] == 7
                                             ? "Wi-Fi password must be at least 8 characters."
                                             : "Invalid value.");
                unchanged();
                same_settings(&baseline);
            } else {
                message("200 OK", "ok", "Saved. Restarting.");
                appconf_t now;
                settings_read(&now);
                CHECK_STR(now.wifi_ssid, ssid);
                CHECK_STR(now.wifi_password, password);
                CHECK_STR(now.tz, "MSK-3");
                CHECK_STR(now.tz_city, "Moscow");
                CHECK(stop_requested == HOST_STOP_RESTART && confirmed_before_change);
                same_settings(&now);
            }
        }
    }
}

static void test_clock(void)
{
    static const char *const bad[] = { "{",
                                       "{}",
                                       "{\"unix\":\"1798761600\"}",
                                       "{\"unix\":1798761600.5}",
                                       "{\"unix\":1767225599}",
                                       "{\"unix\":4102444800}",
                                       "{\"unix\":4102444801}" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        reset_case();
        request("/api/clock", HTTP_POST, NULL, bad[i]);
        /* OpenAPI /api/clock and specification Web UI: integer, [2026, 2100). */
        error("400 Bad Request", "Invalid value.");
        unchanged();
    }
    const int64_t allowed[] = { 1767225600LL, 1798761600LL, 4102444799LL };
    for (size_t i = 0; i < sizeof allowed / sizeof allowed[0]; i++) {
        reset_case();
        char body[64];
        snprintf(body, sizeof body, "{\"unix\":%lld}", (long long)allowed[i]);
        request("/api/clock", HTTP_POST, NULL, body);
        saved();
        CHECK(clock_seconds == allowed[i]);
    }
    reset_case();
    set_initial_setting("time_auto", "1");
    request("/api/clock", HTTP_POST, NULL, "{\"unix\":1798761600}");
    error("400 Bad Request", "Time is set automatically.");
    CHECK(clock_seconds == HOST_CLOCK_MIN);
    reset_case();
    clock_fails = true;
    request("/api/clock", HTTP_POST, NULL, "{\"unix\":1798761600}");
    error("400 Bad Request", "Invalid value.");
    unchanged();
}

static void test_body_limits(void)
{
    static const struct {
        const char *uri, *query, *body;
        size_t      limit;
        const char *problem;
    } cases[] = {
        { "/api/settings", NULL, "{\"menu_idle_min\":7}", 511, "Invalid request." },
        { "/api/wifi", NULL, "{\"ssid\":\"New\"}", 511, "Invalid request." },
        { "/api/time", NULL, "{\"tz\":\"MSK-3\"}", 511, "Invalid request." },
        { "/api/clock", NULL, "{\"unix\":1798761600}", 511, "Invalid request." },
        { "/api/apps/settings", "app=beta", "{\"label\":\"new\"}", 6912, "Invalid request." },
        { "/api/sources", NULL, "{\"sources\":[\"https://one.example\"]}", 2048, "Invalid source URL." },
        { "/api/apps/install", "app=gamma&source=0", INSTALL_BODY, 2048, "Invalid request." },
    };
    char body[6914];
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        for (size_t extra = 0; extra <= 1; extra++) {
            reset_case();
            memset(body, ' ', cases[i].limit + extra);
            memcpy(body, cases[i].body, strlen(cases[i].body));
            body[cases[i].limit + extra] = '\0';
            request(cases[i].uri, HTTP_POST, cases[i].query, body);
            /* OpenAPI route descriptions: exact body limit accepted; one past refused. */
            if (extra) {
                error("400 Bad Request", cases[i].problem);
                unchanged();
            } else {
                CHECK_STR(response.status, "200 OK");
            }
        }
        reset_case();
        request(cases[i].uri, HTTP_POST, cases[i].query, "");
        error("400 Bad Request", cases[i].problem);
        unchanged();
        reset_case();
        receive_fails = true;
        request(cases[i].uri, HTTP_POST, cases[i].query, cases[i].body);
        error("400 Bad Request", cases[i].problem);
        unchanged();
    }
}

static void test_busy_and_storage(void)
{
    static const struct {
        const char *uri, *query, *body;
    } cases[] = {
        { "/api/settings", NULL, "{\"menu_idle_min\":7}" },
        { "/api/wifi", NULL, "{\"ssid\":\"New\"}" },
        { "/api/time", NULL, "{\"tz\":\"MSK-3\"}" },
        { "/api/clock", NULL, "{\"unix\":1798761600}" },
        { "/api/apps/settings", "app=beta", "{\"label\":\"new\"}" },
        { "/api/apps/remove", "app=beta", NULL },
        { "/api/glyphs/remove", "name=latin", NULL },
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        reset_case();
        event_fails = true;
        request(cases[i].uri, HTTP_POST, cases[i].query, cases[i].body);
        /* OpenAPI named routes: unavailable event loop returns busy and changes nothing. */
        error("503 Service Unavailable", "Device busy.");
        unchanged();
    }
    for (size_t i = 0; i < 3; i++) {
        for (int fault = 0; fault < 5; fault++) {
            reset_case();
            if (fault == 0) {
                nvs_fake_faults.open = ESP_FAIL;
            }
            if (fault == 1) {
                nvs_fake_faults.sets_before_full = 0;
            }
            if (fault == 2) {
                nvs_fake_faults.commit = ESP_FAIL;
            }
            if (fault >= 3) {
                nvs_fake_faults.sets_before_full = baseline_writes + (fault == 3 ? 1 : 5);
            }
            request(cases[i].uri, HTTP_POST, NULL, cases[i].body);
            /* OpenAPI settings routes; settings.h: storage failure leaves active settings. */
            error("500 Internal Server Error", "Storage error.");
            appconf_t now;
            settings_read(&now);
            CHECK(memcmp(&now, &baseline, sizeof now) == 0 && stop_requested == -1);
        }
    }
}

static void test_confirm_and_stop(void)
{
    const host_answer_t answers[] = { HOST_ANSWER_NOT_CONFIRMED, HOST_ANSWER_BUSY, HOST_ANSWER_CONFIRMED };
    for (int wifi = 0; wifi < 2; wifi++) {
        for (size_t i = 0; i < sizeof answers / sizeof answers[0]; i++) {
            reset_case();
            confirmation_answer = answers[i];
            request(wifi ? "/api/wifi" : "/api/reset", HTTP_POST, NULL, wifi ? "{\"ssid\":\"New\"}" : NULL);
            /* specification.md Perinkpheral OS screens: complete questions,
             * action labels and icons identify what the person approves. */
            char question[192];
            snprintf(question, sizeof question, "%s %s", question_first, question_second);
            CHECK_STR(question, wifi ? "Join New?" : "Factory reset?");
            CHECK(question_icon == (wifi ? GFX_ICON_SIGNAL : GFX_ICON_WARNING));
            CHECK_STR(question_action, wifi ? "Join" : "Reset");
            /* OpenAPI /api/reset, /api/wifi: on-device confirmation precedes effects. */
            if (answers[i] == HOST_ANSWER_CONFIRMED) {
                message("200 OK", "ok", wifi ? "Saved. Restarting." : "Reset. Restarting.");
                CHECK(stop_requested == (wifi ? HOST_STOP_RESTART : HOST_STOP_FACTORY_RESET));
                CHECK(confirmed_before_change);
            } else {
                error(i == 0 ? "403 Forbidden" : "503 Service Unavailable",
                      i == 0 ? "Not confirmed." : "Device busy.");
                unchanged();
            }
        }
    }
    reset_case();
    request("/api/restart", HTTP_POST, NULL, NULL);
    /* OpenAPI /api/restart; host.h: send the response before scheduling the stop. */
    message("200 OK", "ok", "Restarting.");
    CHECK(stop_requested == HOST_STOP_RESTART && stop_after_response);
}

static void test_app_settings(void)
{
    static const struct {
        const char *body, *problem;
    } bad[] = {
        { "{", "Invalid request." },
        { "[]", "Invalid request." },
        { "{\"label\":7}", "Invalid value: label." },
        { "{\"missing\":\"x\"}", "Invalid value: missing." },
        { "{\"label\":\"new\",\"hidden\":\"2\"}", "Invalid value: hidden." },
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        reset_case();
        request("/api/apps/settings", HTTP_POST, "app=beta", bad[i].body);
        /* OpenAPI /api/apps/settings: validate all values before any write. */
        error("400 Bad Request", bad[i].problem);
        unchanged();
        char value[256] = "";
        CHECK(app_kv_get("beta", "label", value, sizeof value) == 8);
        CHECK_STR(value, "beta-old");
    }
    reset_case();
    request("/api/apps/settings", HTTP_POST, "app=beta", "{}");
    /* OpenAPI /api/apps/settings: omitted keys unchanged, not a missing-field error. */
    saved();
    unchanged();
    reset_case();
    request("/api/apps/settings", HTTP_POST, "app=beta", "{\"label\":\"new\",\"hidden\":\"1\"}");
    /* OpenAPI /api/apps/settings: hidden keys writable; notify the selected app. */
    saved();
    char value[256] = "";
    CHECK(app_kv_get("beta", "label", value, sizeof value) == 3);
    CHECK_STR(value, "new");
    CHECK(app_kv_get("beta", "hidden", value, sizeof value) == 1 && value[0] == '1');
    CHECK(delivered[1] && hurried[1] && !delivered[0] && !hurried[0]);
    memset(value, 0, sizeof value);
    CHECK(app_kv_get("alpha", "label", value, sizeof value) == 9);
    CHECK_STR(value, "alpha-old");
    reset_case();
    request("/api/apps/settings", HTTP_POST, "app=beta", "{\"label\":\"\",\"token\":\"\"}");
    /* OpenAPI: empty ordinary text overrides default; empty secret deletes its key. */
    saved();
    CHECK(app_kv_get("beta", "label", value, sizeof value) == 0);
    CHECK(app_kv_get("beta", "token", value, sizeof value) == HOST_ERR_NOT_FOUND);
    reset_case();
    request("/api/apps/settings", HTTP_POST, "app=beta", "{\"server\":\"https://new.example\"}");
    /* OpenAPI: changing destination removes declared secrets before new credentials. */
    saved();
    CHECK(app_kv_get("beta", "token", value, sizeof value) == HOST_ERR_NOT_FOUND);
    memset(value, 0, sizeof value);
    CHECK(app_kv_get("beta", "server", value, sizeof value) == 19);
    CHECK_STR(value, "https://new.example");
    for (int size = 255; size <= 256; size++) {
        reset_case();
        char body[280];
        strcpy(body, "{\"label\":\"");
        memset(body + 10, 'a', (size_t)size);
        strcpy(body + 10 + size, "\"}");
        request("/api/apps/settings", HTTP_POST, "app=beta", body);
        /* OpenAPI: value maximum is 255 bytes. */
        if (size == 255) {
            saved();
            CHECK(app_kv_get("beta", "label", value, sizeof value) == 255);
        } else {
            error("400 Bad Request", "Invalid value: label.");
            unchanged();
        }
    }
    for (int fault = 0; fault < 4; fault++) {
        reset_case();
        if (fault == 0) {
            nvs_fake_faults.open = ESP_FAIL;
        }
        if (fault == 1) {
            nvs_fake_faults.sets_before_full = 0;
        }
        if (fault == 2) {
            manifest_fails = true;
        }
        if (fault == 3) {
            delivery_fails = true;
        }
        request("/api/apps/settings", HTTP_POST, "app=beta", "{\"label\":\"new\"}");
        /* OpenAPI: save failures mapped to storage/no-space, unreadable form invalid;
         * host.h: a delivery can fail independently of a successful saved value. */
        if (fault == 0) {
            error("500 Internal Server Error", "Storage error.");
        }
        if (fault == 1) {
            error("507 Insufficient Storage", "Not enough storage.");
        }
        if (fault == 2) {
            error("400 Bad Request", "Invalid request.");
        }
        if (fault == 3) {
            saved();
            CHECK(hurried[1]);
        } else {
            unchanged();
        }
    }
}

static void test_storage_reads_and_partial_saves(void)
{
    for (int data = 0; data < 2; data++) {
        reset_case();
        failed_read_key = "label";
        fail_read_data = data != 0;
        request("/api/apps", HTTP_GET, NULL, NULL);
        json_t *json = response_tree("200 OK");
        /* OpenAPI App.values/AppSetting.unavailable: failed size or data reads
         * omit the stored value, mark the field unavailable, and never write. */
        CHECK(read_fault_reached);
        const json_t *app = json_at(json, 1);
        CHECK(json_get(json_get(app, "values"), "label") == NULL);
        CHECK(json_is_true(json_get(json_at(json_get(app, "settings"), 0), "unavailable")));
        json_free(json);
        unchanged();

        reset_case();
        failed_read_key = "server";
        fail_read_data = data != 0;
        request("/api/apps/settings", HTTP_POST, "app=beta",
                "{\"server\":\"https://new.example\",\"token\":\"replacement\"}");
        /* OpenAPI /api/apps/settings: read failure is a storage error; before
         * deciding whether a destination changed, no secret may be discarded. */
        error("500 Internal Server Error", "Storage error.");
        CHECK(read_fault_reached);
        unchanged();
        failed_read_key = NULL;
        char token[32] = { 0 };
        CHECK(app_kv_get("beta", "token", token, sizeof token) == 10);
        CHECK_STR(token, "old-secret");
    }
    for (int writes = 0; writes <= 1; writes++) {
        reset_case();
        nvs_fake_faults.sets_before_full = baseline_writes + writes;
        request("/api/apps/settings", HTTP_POST, "app=beta",
                "{\"server\":\"https://new.example\",\"token\":\"replacement\",\"label\":\"new\"}");
        /* OpenAPI /api/apps/settings: destinations change only after clearing
         * old secrets; partial saves notify and reschedule after any successful
         * write or deletion. A failed replacement never restores the old token. */
        error("507 Insufficient Storage", "Not enough storage.");
        CHECK(delivered[1] && hurried[1]);
        CHECK(!nvs_fake_has("appkv", "a.beta", "token"));
        CHECK(nvs_fake_writes() == baseline_writes + writes + 1);
        char value[64] = { 0 };
        CHECK(app_kv_get("beta", "server", value, sizeof value) == 19);
        CHECK_STR(value, writes ? "https://new.example" : "https://old.example");
        memset(value, 0, sizeof value);
        CHECK(app_kv_get("beta", "label", value, sizeof value) == 8);
        CHECK_STR(value, "beta-old");
    }
}

static void test_app_queries_remove(void)
{
    const char *const queries[] = { NULL, "app=missing", "app=12345678901234", "app=../beta" };
    const char *const routes[] = { "/api/apps/settings", "/api/apps/remove" };
    for (size_t r = 0; r < sizeof routes / sizeof routes[0]; r++) {
        for (size_t q = 0; q < sizeof queries / sizeof queries[0]; q++) {
            reset_case();
            request(routes[r], HTTP_POST, queries[q], "{\"label\":\"new\"}");
            /* OpenAPI App parameter: unknown/missing installed application is 404. */
            error("404 Not Found", "App not found.");
            unchanged();
        }
    }
    const char *consents[] = { "app=beta", "app=beta&forget=0", "app=beta&forget=2", "app=beta&forget=x",
                               "app=beta&forget=1" };
    for (size_t choice = 0; choice < sizeof consents / sizeof consents[0]; choice++) {
        bool forget = choice == 4;
        reset_case();
        request("/api/apps/remove", HTTP_POST, consents[choice], NULL);
        /* OpenAPI /api/apps/remove; launcher.h: remove files, retain values unless asked. */
        message("200 OK", "ok", "Removed.");
        CHECK(files_present[0] && !files_present[1] && installed_count == 1);
        CHECK_STR(installed[0].name, "alpha");
        char value[256] = "";
        CHECK(app_kv_get("beta", "label", value, sizeof value) == (forget ? HOST_ERR_NOT_FOUND : 8));
        if (!forget) {
            CHECK_STR(value, "beta-old");
            CHECK(nvs_fake_has("appkv", "a.beta", "token"));
            memset(value, 0, sizeof value);
            CHECK(app_kv_get("alpha", "label", value, sizeof value) == 9);
            CHECK_STR(value, "alpha-old");
        }
        CHECK(stop_requested == -1);
        request("/api/apps/removed", HTTP_GET, NULL, NULL);
        json_t *json = response_tree("200 OK");
        /* OpenAPI /api/apps/removed: retained stores, not a removal history. */
        CHECK(json_is_array(json) && json_count(json) == (forget ? 0 : 1));
        if (!forget && json_count(json) > 0) {
            CHECK_STR(json_at(json, 0)->text, "beta");
        }
        json_free(json);
    }
    for (int failure = 0; failure < 2; failure++) {
        reset_case();
        writer_fails = failure == 0;
        remove_fails = failure == 1;
        request("/api/apps/remove", HTTP_POST, "app=beta&forget=1", NULL);
        /* OpenAPI /api/apps/remove: busy/storage failures preserve the application. */
        error(failure == 0 ? "503 Service Unavailable" : "500 Internal Server Error",
              failure == 0 ? "Device busy." : "Storage error.");
        unchanged();
        CHECK(files_present[1]);
    }
    reset_case();
    query_fails = true;
    request("/api/apps/remove", HTTP_POST, "app=beta", NULL);
    error("404 Not Found", "App not found.");
    unchanged();
}

static void test_order(void)
{
    /* OpenAPI /api/apps/order: the installed applications' names in the order the
     * menu lists them; the device keeps them as the menu's order. */
    reset_case();
    request("/api/apps/order", HTTP_POST, NULL, "{\"order\":[\"beta\",\"alpha\"]}");
    saved();
    CHECK(ordered_count == 2 && !strcmp(ordered_names[0], "beta") && !strcmp(ordered_names[1], "alpha"));
    /* Refused bodies never reach the store: the saved settings stay as they were. */
    static const struct {
        const char *body;
        const char *problem;
    } refused[] = {
        { "", "Invalid request." },
        { "{", "Invalid request." },
        { "[]", "Invalid request." },
        { "{\"order\":\"beta\"}", "Invalid request." },
        { "{\"order\":[1]}", "Invalid request." },
        { "{\"order\":[null]}", "Invalid request." },
        { "{\"order\":[]}", "Invalid order." },
        { "{\"order\":[\"beta\"]}", "Invalid order." },
        { "{\"order\":[\"beta\",\"beta\"]}", "Invalid order." },
        { "{\"order\":[\"beta\",\"gamma\"]}", "Invalid order." },
        { "{\"order\":[\"beta\",\"alpha\",\"gamma\"]}", "Invalid order." },
    };
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        reset_case();
        request("/api/apps/order", HTTP_POST, NULL, refused[i].body);
        error("400 Bad Request", refused[i].problem);
        unchanged();
    }
    /* A body past the limit is refused before parsing. */
    char large[1200];
    snprintf(large, sizeof large, "{\"order\":[\"%*s\"]}", 1100, "");
    reset_case();
    request("/api/apps/order", HTTP_POST, NULL, large);
    error("400 Bad Request", "Invalid request.");
    unchanged();
    /* A well-formed list with more names than can be installed is no permutation. */
    char   many[192];
    size_t at = (size_t)snprintf(many, sizeof many, "{\"order\":[");
    for (int i = 0; i < 25; i++) {
        at += (size_t)snprintf(many + at, sizeof many - at, "%s\"x\"", i > 0 ? "," : "");
    }
    snprintf(many + at, sizeof many - at, "]}");
    reset_case();
    request("/api/apps/order", HTTP_POST, NULL, many);
    error("400 Bad Request", "Invalid order.");
    unchanged();
    /* The store and the event loop decide the answer; neither changes the settings. */
    reset_case();
    order_store_result = LAUNCHER_ORDER_NOT_SAVED;
    request("/api/apps/order", HTTP_POST, NULL, "{\"order\":[\"beta\",\"alpha\"]}");
    error("500 Internal Server Error", "Storage error.");
    unchanged();
    /* While a row is being moved in the device's menu the request is refused; it can be
     * made again once the move is kept or put back. */
    reset_case();
    order_moving = true;
    request("/api/apps/order", HTTP_POST, NULL, "{\"order\":[\"beta\",\"alpha\"]}");
    error("503 Service Unavailable", "Device busy.");
    unchanged();
    reset_case();
    event_fails = true;
    request("/api/apps/order", HTTP_POST, NULL, "{\"order\":[\"beta\",\"alpha\"]}");
    error("503 Service Unavailable", "Device busy.");
    unchanged();
}

static void app_facts(const json_t *app)
{
    /* OpenAPI App: all declared facts survive the response; the expectations
     * are the valid manifest fixture, not values inferred from the handler. */
    const char *flags[] = { "system", "writes_files", "fullscreen" };
    for (size_t i = 0; i < sizeof flags / sizeof flags[0]; i++) {
        CHECK(json_is_bool(json_get(app, flags[i])));
        CHECK(json_is_true(json_get(app, flags[i])) == (i != 0));
    }
    const char *facts[] = { "hosts", "polls", "intents", "companion", "icon", "description", "settings" };
    json_t     *manifest = json_parse(manifests[1]);
    for (size_t i = 0; i < sizeof facts / sizeof facts[0]; i++) {
        char *expected = json_print(json_get(manifest, facts[i]));
        char *actual = json_print(json_get(app, facts[i]));
        CHECK(expected != NULL && actual != NULL);
        if (expected != NULL && actual != NULL) {
            CHECK_STR(actual, expected);
        }
        free(expected);
        free(actual);
    }
    json_free(manifest);
}
static const char translated_manifest[] =
    "{\"description\":\"Translated\",\"settings\":{"
    "\"label\":{\"title\":\"Translated label\",\"help\":\"Translated help\",\"description\":\"Wrong help\"},"
    "\"style\":{\"title\":\"Translated style\",\"help\":\"Translated style help\","
    "\"options\":{\"plain\":\"Simple\"}}}}";

static void test_lists(void)
{
    reset_case();
    request("/api/apps", HTTP_GET, NULL, NULL);
    json_t *json = response_tree("200 OK");
    /* OpenAPI App/values: names/versions, stored strings, secrets only as booleans. */
    CHECK(json_is_array(json) && json_count(json) == 2);
    CHECK_STR(json_get(json_at(json, 0), "name")->text, "alpha");
    CHECK_STR(json_string_value(json_get(json_at(json, 0), "title")), "Alpha");
    CHECK_STR(json_string_value(json_get(json_at(json, 0), "version")), "1.0.0");
    const json_t *beta = json_at(json, 1), *values = json_get(beta, "values");
    CHECK_STR(json_get(beta, "name")->text, "beta");
    CHECK_STR(json_get(beta, "title")->text, "Beta");
    CHECK_STR(json_get(beta, "version")->text, "2.0.0");
    app_facts(beta);
    CHECK_STR(json_get(values, "label")->text, "beta-old");
    CHECK(json_is_true(json_get(values, "token")));
    CHECK(json_get(values, "hidden") == NULL);
    json_free(json);
    unchanged();
    reset_case();
    installed_count = 0;
    request("/api/apps", HTTP_GET, NULL, NULL);
    json = response_tree("200 OK");
    CHECK(json_is_array(json) && json_count(json) == 0);
    json_free(json);
    for (int failure = 0; failure < 3; failure++) {
        reset_case();
        if (failure == 0) {
            event_fails = true;
        }
        if (failure == 1) {
            manifest_fails = true;
        }
        if (failure == 2) {
            manifest_failure_name = "beta";
        }
        esp_err_t result = request_bytes("/api/apps", HTTP_GET, NULL, NULL, 0);
        /* OpenAPI /api/apps: failure before streaming is 503; after start, cut short. */
        if (failure < 2) {
            CHECK(result == ESP_OK);
            error("503 Service Unavailable", "Applications unavailable.");
        } else {
            CHECK(result == ESP_FAIL && response.started && !response.complete);
            CHECK(json_parse(response.body) == NULL);
        }
        unchanged();
    }
    reset_case();
    set_initial_setting("language", "ru");
    translation_text = translated_manifest;
    request("/api/apps", HTTP_GET, NULL, NULL);
    json = response_tree("200 OK");
    /* OpenAPI App: manifest descriptions and setting labels are translated. */
    CHECK_STR(json_get(json_at(json, 1), "description")->text, "Translated");
    CHECK_STR(json_get(json_at(json_get(json_at(json, 1), "settings"), 0), "title")->text,
              "Translated label");
    const json_t *settings = json_get(json_at(json, 1), "settings");
    CHECK_STR(json_get(json_at(settings, 0), "help")->text, "Translated help");
    const json_t *style = json_at(settings, 4);
    CHECK_STR(json_get(style, "title")->text, "Translated style");
    CHECK_STR(json_get(style, "help")->text, "Translated style help");
    const json_t *options = json_get(style, "options"), *labels = json_get(style, "labels");
    CHECK(json_count(options) == 2 && json_count(labels) == 2);
    CHECK_STR(json_at(options, 0)->text, "plain");
    CHECK_STR(json_at(options, 1)->text, "bold");
    CHECK_STR(json_at(labels, 0)->text, "Simple");
    CHECK_STR(json_at(labels, 1)->text, "bold");
    json_free(json);
    translation_fails = true;
    request("/api/apps", HTTP_GET, NULL, NULL);
    json = response_tree("200 OK");
    /* app_store.h read_translation: unavailable translation falls back to manifest. */
    CHECK_STR(json_get(json_at(json_get(json_at(json, 1), "settings"), 0), "title")->text, "Label");
    app_facts(json_at(json, 1));
    json_free(json);
    reset_case();
    for (int i = 0; i < 17; i++) {
        char name[16];
        snprintf(name, sizeof name, "a.gone%d", i);
        nvs_fake_put_blob("appkv", name, "label", "kept", 4);
    }
    request("/api/apps/removed", HTTP_GET, NULL, NULL);
    json = response_tree("200 OK");
    /* OpenAPI /api/apps/removed: at most 16 distinct orphan names with retained blobs. */
    CHECK(json_count(json) == 16);
    const json_t *entry;
    json_for_each(entry, json)
    {
        CHECK(json_is_string(entry) && strncmp(entry->text, "gone", 4) == 0);
        for (const json_t *next = entry->next; next != NULL; next = next->next) {
            CHECK(strcmp(entry->text, next->text) != 0);
        }
    }
    json_free(json);
}

static void test_sources_catalog(void)
{
    reset_case();
    request("/api/sources", HTTP_GET, NULL, NULL);
    json_t *json = response_tree("200 OK");
    /* OpenAPI /api/sources and catalog.h: official source always first. */
    CHECK_STR(json_at(json_get(json, "sources"), 0)->text, CATALOG_OFFICIAL_SOURCE);
    json_free(json);
    char source_posts[2][1024];
    snprintf(source_posts[0], sizeof source_posts[0], "{\"sources\":[\"%s\",\"https://one.example\",\"%s\"]}",
             CATALOG_OFFICIAL_SOURCE, CATALOG_OFFICIAL_SOURCE);
    snprintf(source_posts[1], sizeof source_posts[1], "{\"sources\":[\"https://one.example\",\"%s\"]}",
             CATALOG_OFFICIAL_SOURCE);
    for (size_t i = 0; i < sizeof source_posts / sizeof source_posts[0]; i++) {
        reset_case();
        request("/api/sources", HTTP_POST, NULL, source_posts[i]);
        saved();
        /* OpenAPI /api/sources: the fixed official source is always first,
         * never duplicated or stored among the user's added sources. */
        char stored[CATALOG_SOURCES_TEXT_MAX];
        settings_load_sources(stored, sizeof stored);
        char expected[CATALOG_SOURCES_TEXT_MAX];
        snprintf(expected, sizeof expected, "%s\nhttps://one.example\n", CATALOG_OFFICIAL_SOURCE);
        CHECK_STR(stored, expected);
        request("/api/sources", HTTP_GET, NULL, NULL);
        json = response_tree("200 OK");
        CHECK(json_count(json_get(json, "sources")) == 2);
        CHECK_STR(json_at(json_get(json, "sources"), 0)->text, CATALOG_OFFICIAL_SOURCE);
        CHECK_STR(json_at(json_get(json, "sources"), 1)->text, "https://one.example");
        json_free(json);
        request("/api/sources", HTTP_POST, NULL, "{\"sources\":[]}");
        saved();
        settings_start("a1b2");
        settings_load_sources(stored, sizeof stored);
        snprintf(expected, sizeof expected, "%s\n", CATALOG_OFFICIAL_SOURCE);
        CHECK_STR(stored, expected);
        request("/api/sources", HTTP_GET, NULL, NULL);
        json = response_tree("200 OK");
        CHECK(json_is_object(json));
        CHECK(json_is_array(json_get(json, "sources")) && json_count(json_get(json, "sources")) == 1);
        CHECK_STR(json_string_value(json_at(json_get(json, "sources"), 0)), CATALOG_OFFICIAL_SOURCE);
        json_free(json);
    }
    const char *const bad[] = { "{",
                                "{}",
                                "{\"sources\":false}",
                                "{\"sources\":[7]}",
                                "{\"sources\":[\"\"]}",
                                "{\"sources\":[\"http://bad.example\"]}" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        reset_case();
        request("/api/sources", HTTP_POST, NULL, bad[i]);
        /* OpenAPI /api/sources: required array of HTTPS addresses. */
        error("400 Bad Request", "Invalid source URL.");
        unchanged();
    }
    reset_case();
    request("/api/sources", HTTP_POST, NULL,
            "{\"sources\":[\"https://one.example/\",\"https://two.example\",\"https://three.example\"]}");
    saved();
    request("/api/sources", HTTP_GET, NULL, NULL);
    json = response_tree("200 OK");
    CHECK(json_count(json_get(json, "sources")) == 4);
    CHECK_STR(json_at(json_get(json, "sources"), 1)->text, "https://one.example");
    char expected_sources[768];
    snprintf(
        expected_sources, sizeof expected_sources,
        "{\"sources\":[\"%s\",\"https://one.example\",\"https://two.example\",\"https://three.example\"]}",
        CATALOG_OFFICIAL_SOURCE);
    json_literal(json, expected_sources);
    json_free(json);
    request("/api/catalog", HTTP_GET, "source=2", NULL);
    /* OpenAPI /api/catalog: source index resolves against the saved list. */
    json = response_tree("200 OK");
    CHECK(json_is_array(json_get(json, "apps")));
    /* OpenAPI /api/catalog: catalog.json is forwarded without changing fields. */
    json_literal(json,
                 "{\"catalog_version\":29,\"apps\":[{\"name\":\"gamma\",\"title\":\"Gamma catalog title\","
                 "\"version\":\"1.2.3\",\"description\":\"Catalog fixture description\","
                 "\"author\":\"Catalog fixture author\",\"abi\":3,\"firmware\":\"0.2.1\"}]}");
    CHECK_STR(fetched_url, "https://two.example/catalog.json");
    json_free(json);
    reset_case();
    request("/api/sources", HTTP_POST, NULL,
            "{\"sources\":[\"https://a.example\",\"https://b.example\",\"https://c.example\",\"https://"
            "d.example\"]}");
    error("400 Bad Request", "Too many sources.");
    unchanged();
    for (int size = 127; size <= 128; size++) {
        reset_case();
        char body[180];
        strcpy(body, "{\"sources\":[\"https://");
        memset(body + strlen(body), 'a', (size_t)size - 8);
        strcpy(body + 13 + size, "\"]}");
        request("/api/sources", HTTP_POST, NULL, body);
        /* OpenAPI /api/sources: URLs at 127 bytes fit; 128 bytes do not. */
        if (size == 127) {
            saved();
        } else {
            error("400 Bad Request", "Invalid source URL.");
            unchanged();
        }
    }
    const char *const missing[] = { NULL, "source=4", "source=-1" };
    for (size_t i = 0; i < sizeof missing / sizeof missing[0]; i++) {
        reset_case();
        request("/api/catalog", HTTP_GET, missing[i], NULL);
        error("404 Not Found", "Source not found.");
        unchanged();
    }
    for (int failure = 0; failure < 3; failure++) {
        reset_case();
        fetch_fails = failure < 2;
        fetch_status = failure == 0 ? 404 : HOST_FAILED_NO_MEMORY;
        fetch_cut = failure == 2;
        esp_err_t result = request_bytes("/api/catalog", HTTP_GET, "source=0", NULL, 0);
        /* OpenAPI /api/catalog: upstream/memory errors; incomplete streaming has no final chunk. */
        if (failure == 0) {
            error("502 Bad Gateway", "Source unavailable (HTTP 404).");
        }
        if (failure == 1) {
            error("503 Service Unavailable", "Not enough memory.");
        }
        if (failure == 2) {
            CHECK(result == ESP_FAIL && response.started && !response.complete);
        }
        unchanged();
    }
    reset_case();
    nvs_fake_faults.open = ESP_FAIL;
    request("/api/sources", HTTP_POST, NULL, "{\"sources\":[]}");
    error("500 Internal Server Error", "Storage error.");
    unchanged();
}

static void test_certificate_list(void)
{
    for (int fault = 0; fault < 5; fault++) {
        reset_case();
        certificate_present = true;
        file_size_fails = fault == 1;
        file_read_fails = fault == 2;
        certificate_parse_fails = fault == 3;
        certificate_subject_fails = fault == 4;
        request("/api/apps", HTTP_GET, NULL, NULL);
        json_t       *json = response_tree("200 OK");
        const json_t *trusts = json_get(json_at(json, 1), "trusts");
        /* OpenAPI App: the list still describes the installed application and
         * its values; trusts carries authority names when the certificate is read. */
        CHECK_STR(json_get(json_at(json, 1), "name")->text, "beta");
        CHECK_STR(json_get(json_get(json_at(json, 1), "values"), "label")->text, "beta-old");
        CHECK(json_is_array(trusts) && json_count(trusts) == 1);
        CHECK(json_is_string(json_at(trusts, 0)));
        if (json_is_string(json_at(trusts, 0))) {
            /* OpenAPI App.trusts: a readable certificate identifies its
             * authority. A full DN or the common name may identify it. */
            if (fault == 0) {
                CHECK(strstr(json_at(trusts, 0)->text, "NumericString regression CA") != NULL);
            } else {
                /* OpenAPI App.trusts: retain a nonempty authority identifier
                 * when the subject cannot be read; no exact fallback spelling. */
                CHECK(json_at(trusts, 0)->text[0] != '\0');
            }
        }
        json_free(json);
        unchanged();
    }
}

static void add_package_certificates(json_t *body)
{
    package_manifest = CERTIFICATE_MANIFEST;
    json_t *files = (json_t *)json_get(body, "files");
    json_t *manifest = files->child->next;
    files->child->next = NULL;
    const char *names[] = { "root.der", "second.der" };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        json_t *file = json_new_object();
        json_add_string(file, "name", names[i]);
        json_add_number(file, "size", i == 0 ? sizeof root_certificate : sizeof second_certificate);
        json_add_string(file, "sha256", i == 0 ? CERTIFICATE_HASH : SECOND_CERTIFICATE_HASH);
        json_array_add(files, file);
    }
    json_remove(manifest, "size");
    json_remove(manifest, "sha256");
    json_add_number(manifest, "size", strlen(package_manifest));
    json_add_string(manifest, "sha256", CERTIFICATE_MANIFEST_HASH);
    json_array_add(files, manifest);
}

static void test_install(void)
{
    reset_case();
    request("/api/apps/install", HTTP_POST, "app=gamma&source=0", INSTALL_BODY);
    /* OpenAPI /api/apps/install: index zero identifies the fixed official URL. */
    message("200 OK", "ok", "Installed.");
    CHECK(installed_source_index == 0);
    CHECK_STR(installed_source, CATALOG_OFFICIAL_SOURCE);
    reset_case();
    assert(settings_save_sources("https://one.example\nhttps://two.example\n") == ESP_OK);
    request("/api/apps/install", HTTP_POST, "app=gamma&source=2", INSTALL_BODY);
    /* OpenAPI /api/apps/install: selected source, name, version and complete hashed files. */
    message("200 OK", "ok", "Installed.");
    CHECK_STR(installed_source, "https://two.example");
    CHECK(installed_source_index == 2 && installed_authorities == 0);
    CHECK_STR(installed_name, "gamma");
    CHECK_STR(installed_version, "1.2.3");
    json_t *files = json_parse(installed_files);
    CHECK(json_count(files) == 2);
    CHECK_STR(json_get(json_at(files, 0), "name")->text, "app.wasm");
    CHECK_STR(json_get(json_at(files, 1), "name")->text, "manifest.json");
    json_t *package = json_parse(INSTALL_BODY);
    same_json(files, json_get(package, "files"));
    json_free(package);
    CHECK(json_get(json_at(files, 0), "size")->number == 8);
    CHECK(json_get(json_at(files, 1), "size")->number == 58);
    CHECK_STR(json_get(json_at(files, 1), "sha256")->text, HASH_TEXT);
    json_free(files);
    const char *const bad[] = { "{", "{}", "{\"files\":false}", "{\"files\":[]}" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        reset_case();
        request("/api/apps/install", HTTP_POST, "app=gamma&source=0", bad[i]);
        error("400 Bad Request", "Invalid request.");
        unchanged();
        CHECK(installed_name[0] == '\0');
    }
    const char *const bad_queries[] = { NULL, "source=0", "app=gamma", "app=UPPER&source=0",
                                        "app=gamma&source=4" };
    for (size_t i = 0; i < sizeof bad_queries / sizeof bad_queries[0]; i++) {
        reset_case();
        request("/api/apps/install", HTTP_POST, bad_queries[i], INSTALL_BODY);
        error("400 Bad Request", "Invalid request.");
        unchanged();
    }
    static const struct {
        const char *field;
        bool        valid;
    } fields[] = {
        { "\"approved_authorities\":0", true },      { "\"approved_authorities\":2", true },
        { "\"approved_authorities\":-1", false },    { "\"approved_authorities\":3", false },
        { "\"approved_authorities\":\"1\"", false }, { "\"version\":false", false },
    };
    for (size_t i = 0; i < sizeof fields / sizeof fields[0]; i++) {
        reset_case();
        json_t *entry = json_parse(INSTALL_BODY);
        json_remove(entry, "version");
        if (i == 1) {
            add_package_certificates(entry);
        }
        char *base = json_print(entry);
        char  body[1024];
        snprintf(body, sizeof body, "{%s,%s", fields[i].field, base + 1);
        free(base);
        json_free(entry);
        request("/api/apps/install", HTTP_POST, "app=gamma&source=0", body);
        /* OpenAPI /api/apps/install: authority approvals match the downloaded
         * manifest and each named certificate is a hashed package file. */
        if (fields[i].valid) {
            message("200 OK", "ok", "Installed.");
            CHECK(installed_authorities == (i == 0 ? 0 : 2));
            CHECK_STR(installed_version, "");
        } else {
            error("400 Bad Request", "Invalid request.");
            unchanged();
            CHECK(installed_name[0] == '\0');
        }
    }
    static const struct {
        const char *problem, *status;
    } failures[] = {
        { "Not enough storage.", "409 Conflict" },       { "Update Perinkpheral OS.", "409 Conflict" },
        { "Update the app.", "409 Conflict" },           { "Not enough memory.", "503 Service Unavailable" },
        { "Device busy.", "503 Service Unavailable" },   { "Storage error.", "500 Internal Server Error" },
        { "Not confirmed.", "403 Forbidden" },           { "Checksum mismatch.", "502 Bad Gateway" },
        { "Download failed.", "502 Bad Gateway" },       { "Invalid manifest.", "502 Bad Gateway" },
        { "Invalid catalog entry.", "502 Bad Gateway" }, { "Invalid app author.", "502 Bad Gateway" },
        { "Source changed.", "502 Bad Gateway" },        { "App or source changed.", "502 Bad Gateway" },
    };
    for (size_t i = 0; i < sizeof failures / sizeof failures[0]; i++) {
        reset_case();
        install_problem = failures[i].problem;
        request("/api/apps/install", HTTP_POST, "app=gamma&source=0", INSTALL_BODY);
        /* OpenAPI /api/apps/install explicitly lists each status/message mapping. */
        error(failures[i].status, failures[i].problem);
        unchanged();
        CHECK(installed_name[0] == '\0');
    }
    for (int answer = HOST_ANSWER_CONFIRMED; answer <= HOST_ANSWER_BUSY; answer++) {
        reset_case();
        system_package = true;
        confirmation_answer = (host_answer_t)answer;
        request("/api/apps/install", HTTP_POST, "app=gamma&source=0", INSTALL_BODY);
        /* specification.md Perinkpheral OS screens: question and gear icon. */
        char question[192];
        snprintf(question, sizeof question, "%s %s", question_first, question_second);
        CHECK_STR(question, "Install system app?");
        CHECK(question_icon == GFX_ICON_GEAR);
        CHECK_STR(question_action, "Install");
        /* OpenAPI introduction: system packages need the physical confirmation callback. */
        if (answer == HOST_ANSWER_CONFIRMED) {
            message("200 OK", "ok", "Installed.");
        } else {
            error(answer == HOST_ANSWER_BUSY ? "503 Service Unavailable" : "403 Forbidden",
                  answer == HOST_ANSWER_BUSY ? "Device busy." : "Not confirmed.");
        }
    }
}

static void test_authority_refusals(void)
{
    for (int fixture = 0; fixture < 3; fixture++) {
        reset_case();
        json_t *body = json_parse(INSTALL_BODY);
        if (fixture != 0) {
            add_package_certificates(body);
        }
        json_add_number(body, "approved_authorities", fixture == 1 ? 0 : 2);
        if (fixture == 2) {
            json_t *files = (json_t *)json_get(body, "files");
            json_t *missing = files->child->next;
            files->child->next = missing->next;
            missing->next = NULL;
            json_free(missing);
        }
        char *text = json_print(body);
        request("/api/apps/install", HTTP_POST, "app=gamma&source=0", text);
        /* OpenAPI /api/apps/install: count matches the downloaded manifest;
         * every declared certificate must be among the hashed files. */
        error(fixture == 2 ? "502 Bad Gateway" : "403 Forbidden",
              fixture == 2 ? "Invalid manifest." : "Not confirmed.");
        CHECK(installed_name[0] == '\0');
        unchanged();
        free(text);
        json_free(body);
    }
}

static void test_install_refusals(void)
{
    static const struct {
        const char *name;
        int         first_size, second_size;
        bool        valid;
    } cases[] = {
        { "data.bin", 65536, 0, true },     { "data.new", 1, 0, false },
        { "data.new", 65536, 0, false },    { "data.bin", 65537, 0, false },
        { "data.bin", 32768, 32768, true }, { "data.bin", 32769, 32767, false },
        { "data.bin", 65536, 1, false },
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        reset_case();
        json_t *body = json_parse(INSTALL_BODY), *files = (json_t *)json_get(body, "files");
        json_t *last = files->child->next;
        files->child->next = NULL;
        for (int f = 0; f < (cases[i].second_size ? 2 : 1); f++) {
            json_t *file = json_new_object();
            json_add_string(file, "name", f == 0 ? cases[i].name : "second.bin");
            json_add_number(file, "size", f == 0 ? cases[i].first_size : cases[i].second_size);
            json_add_string(file, "sha256", HASH_TEXT);
            json_array_add(files, file);
        }
        json_array_add(files, last);
        char *text = json_print(body);
        request("/api/apps/install", HTTP_POST, "app=gamma&source=0", text);
        /* app_store.h filename rules, app_install.h file-list validation and
         * manifest_limits.h: .new is reserved; data share 65536 bytes rounded
         * per file to 4096-byte blocks, not just the sum of wire byte sizes. */
        if (cases[i].valid) {
            message("200 OK", "ok", "Installed.");
            CHECK_STR(installed_name, "gamma");
        } else {
            error(strstr(cases[i].name, ".new") != NULL ? "502 Bad Gateway" : "400 Bad Request",
                  strstr(cases[i].name, ".new") != NULL ? "Invalid catalog entry." : "Invalid request.");
            unchanged();
            CHECK(installed_name[0] == '\0');
        }
        free(text);
        json_free(body);
    }
}

static void test_status_log_scan(void)
{
    static const struct {
        wifi_phase_t phase;
        const char  *text;
    } phases[] = {
        { WIFI_PHASE_SETUP, "setup" },   { WIFI_PHASE_CONNECTING, "connecting" },
        { WIFI_PHASE_ONLINE, "online" }, { WIFI_PHASE_RESCUE, "rescue" },
        { WIFI_PHASE_OFF, "off" },
    };
    for (size_t i = 0; i < sizeof phases / sizeof phases[0]; i++) {
        reset_case();
        wifi_state.phase = phases[i].phase;
        signal_known = time_known = has_panic = i == 2;
        clock_seconds += 13 * 3600 + 47 * 60;
        request("/api/status", HTTP_GET, NULL, NULL);
        json_t *json = response_tree("200 OK");
        /* OpenAPI Status: units, optional fields, firmware identity and Wi-Fi enum. */
        CHECK_STR(json_get(json, "wifi")->text, phases[i].text);
        CHECK_STR(json_get(json, "name")->text, baseline.device_name);
        CHECK_STR(json_get(json, "mode")->text, "application");
        CHECK_STR(json_get(json, "firmware")->text, "0.2.1");
        CHECK_STR(json_get(json, "slot")->text, "ota_0");
        CHECK_STR(json_get(json, "ssid")->text, "Bench");
        CHECK_STR(json_get(json, "address")->text, "192.0.2.1");
        CHECK_STR(json_get(json, "tz")->text, baseline.tz);
        CHECK_STR(json_get(json, "hostname")->text, baseline.hostname);
        CHECK_STR(json_get(json, "idf")->text, "v5.5.5");
        CHECK_STR(json_get(json, "built")->text, "Nov 30 2026");
        CHECK_STR(json_get(json, "image_id")->text,
                  "0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20");
        CHECK(json_get(json, "ota_protocol")->number == 1);
        CHECK(json_get(json, "partition_table")->number == 0x24a7);
        CHECK(json_get(json, "uptime_s")->number == 123);
        CHECK(json_get(json, "free_memory")->number == 100000);
        CHECK(json_get(json, "least_free_memory")->number == 80000);
        CHECK(json_get(json, "largest_free_block")->number == 64000);
        CHECK(json_get(json, "storage_used")->number == 8192);
        CHECK(json_get(json, "storage_total")->number == 655360);
        CHECK(json_get(json, "reset_reason")->number == 4);
        CHECK(json_get(json, "app_area_used")->number == 1234);
        CHECK(json_get(json, "memory_refusals")->number == 5);
        CHECK(json_get(json, "failed_allocations")->number == 17);
        CHECK(json_is_true(json_get(json, "usb_host")));
        CHECK(json_is_true(json_get(json, "storage_ok")));
        CHECK(json_is_true(json_get(json, "app_area_available")));
        CHECK(!json_is_true(json_get(json, "on_probation")));
        CHECK(json_get(json, "dev_tools") == NULL);
        CHECK((json_get(json, "rssi") != NULL) == signal_known);
        CHECK((json_get(json, "time") != NULL) == time_known);
        CHECK((json_get(json, "last_panic") != NULL) == has_panic);
        if (signal_known) {
            CHECK(json_get(json, "rssi")->number == -57);
        }
        if (has_panic) {
            CHECK_STR(json_get(json, "last_panic")->text, "fault fixture");
        }
        if (time_known) {
            check_local_time(json_get(json, "time"));
        }
        /* app_abi.h and m3_area.h: explicit ABI membership and configured area bytes. */
        CHECK(json_count(json_get(json, "supported_abis")) == 1);
        CHECK(json_at(json_get(json, "supported_abis"), 0)->number == 3);
        CHECK(json_get(json, "app_area")->number == M3_AREA_BYTES);
        json_free(json);
        clock_seconds = HOST_CLOCK_MIN;
        unchanged();
    }
    for (int state = 0; state < 2; state++) {
        reset_case();
        probation = state != 0;
        storage_mounted = area_available = partition_known = state == 0;
        request("/api/status", HTTP_GET, NULL, NULL);
        json_t *json = response_tree("200 OK");
        /* OpenAPI Status: probation and resource availability are booleans,
         * unavailable application memory reports zero usage. Slot is text;
         * no fallback spelling is prescribed for a failed partition lookup. */
        const char *keys[] = { "on_probation", "storage_ok", "app_area_available" };
        const bool  values[] = { probation, storage_mounted, area_available };
        for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
            const json_t *value = json_get(json, keys[i]);
            CHECK(value != NULL && (value->type == JSON_TRUE || value->type == JSON_FALSE));
            CHECK(json_is_true(value) == values[i]);
        }
        CHECK(json_get(json, "app_area_used")->number == (area_available ? 1234 : 0));
        CHECK(json_is_string(json_get(json, "slot")));
        json_free(json);
    }
    reset_case();
    request("/api/log", HTTP_GET, NULL, NULL);
    /* OpenAPI /api/log: log bytes, cursor and boot identity. */
    CHECK_STR(response.status, "200 OK");
    CHECK(strncmp(response.type, "text/plain", 10) == 0 &&
          (response.type[10] == '\0' || response.type[10] == ';'));
    CHECK_STR(response.body, "old\nnew\n");
    CHECK_STR(response.log_end, "100");
    CHECK(response.log_boot[0] != '\0');
    char boot[16];
    strcpy(boot, response.log_boot);
    request("/api/log", HTTP_GET, "since=96", NULL);
    CHECK_STR(response.body, "new\n");
    CHECK_STR(response.log_boot, boot);
    request("/api/log", HTTP_GET, "since=100", NULL);
    CHECK(response.size == 0);
    memset(log_text, 'x', 4096);
    log_text[4096] = '\0';
    log_end = 5000;
    request("/api/log", HTTP_GET, "since=0", NULL);
    CHECK(response.size == 4096);
    CHECK_STR(response.log_end, "5000");
    CHECK_STR(response.log_boot, boot);
    for (int result = WIFI_SCAN_OK; result <= WIFI_SCAN_FAILED; result++) {
        reset_case();
        scan_result = (wifi_scan_result_t)result;
        request("/api/wifi/scan", HTTP_POST, NULL, NULL);
        /* OpenAPI /api/wifi/scan: 16 visible networks, strongest first; scan changes no settings. */
        if (result == WIFI_SCAN_OK) {
            json_t       *json = response_tree("200 OK");
            const json_t *networks = json_get(json, "networks");
            CHECK(json_is_object(json));
            CHECK(json_is_array(networks) && json_count(networks) == 16);
            for (int n = 0; n < 16; n++) {
                char ssid[32];
                snprintf(ssid, sizeof ssid, "Network-%02d", n);
                const json_t *network = json_at(networks, n);
                char          expected[128];
                snprintf(expected, sizeof expected, "{\"ssid\":\"Network-%02d\",\"rssi\":%d,\"secured\":%s}",
                         n, -30 - n, n % 2 == 0 ? "true" : "false");
                json_literal(network, expected);
                CHECK_STR(json_get(network, "ssid")->text, ssid);
                CHECK(json_get(network, "rssi")->number == -30 - n);
                CHECK(json_is_true(json_get(network, "secured")) == (n % 2 == 0));
            }
            json_free(json);
        } else {
            error("503 Service Unavailable", result == WIFI_SCAN_BUSY
                                                 ? "Wi-Fi is busy. Try again shortly."
                                                 : "Could not scan networks. Try again.");
        }
        unchanged();
    }
}

static void make_pack(uint8_t *bytes, size_t size)
{
    /* gfx.h: a complete named pack, aligned in the upload's allocation. The pack
     * format is checked by the real gfx_pack_bytes, not an always-true fake. */
    const struct {
        uint32_t magic;
        uint16_t version;
        uint8_t  faces, reserved;
        uint32_t bytes;
        char     name[12];
    } header = { .magic = 0x594c4750, .version = 1, .bytes = (uint32_t)size, .name = "latin" };
    assert(size >= sizeof header);
    memset(bytes, 0, size);
    memcpy(bytes, &header, sizeof header);
    assert(gfx_pack_bytes(bytes, size) == size);
}

static void test_glyphs(void)
{
    static uint32_t aligned[(32769 + 3) / 4];
    uint8_t        *pack = (uint8_t *)aligned;
    reset_case();
    make_pack(pack, 32768);
    esp_err_t result = request_bytes("/api/glyphs", HTTP_POST, NULL, pack, 32768);
    /* OpenAPI /api/glyphs: complete maximum pack accepted and listed with byte size. */
    CHECK(result == ESP_OK);
    message("200 OK", "ok", "Installed.");
    CHECK(stored_pack_size == 32768 && memcmp(stored_pack, pack, 32768) == 0);
    /* host.h host_redraw: font changes need a full refresh. */
    CHECK(redraws > 0 && partial_redraws == 0);
    request("/api/glyphs", HTTP_GET, NULL, NULL);
    json_t *json = response_tree("200 OK");
    CHECK(json_count(json_get(json, "packs")) == 1);
    if (json_count(json_get(json, "packs")) > 0) {
        CHECK_STR(json_get(json_at(json_get(json, "packs"), 0), "name")->text, "latin");
        CHECK(json_get(json_at(json_get(json, "packs"), 0), "bytes")->number == 32768);
    }
    CHECK(json_get(json, "free")->number == 32768);
    json_literal(json, "{\"packs\":[{\"name\":\"latin\",\"bytes\":32768}],\"free\":32768}");
    json_free(json);
    redraws = 0;
    request("/api/glyphs/remove", HTTP_POST, "name=latin", NULL);
    message("200 OK", "ok", "Removed.");
    CHECK(stored_pack_size == 0);
    CHECK(redraws > 0 && partial_redraws == 0);
    request("/api/glyphs", HTTP_GET, NULL, NULL);
    json = response_tree("200 OK");
    CHECK(json_count(json_get(json, "packs")) == 0 && json_get(json, "free")->number == 65536);
    json_literal(json, "{\"packs\":[],\"free\":65536}");
    json_free(json);
    make_pack(pack, 4096);
    request_bytes("/api/glyphs", HTTP_POST, NULL, pack, 4096);
    message("200 OK", "ok", "Installed.");
    request("/api/glyphs", HTTP_GET, NULL, NULL);
    json = response_tree("200 OK");
    /* OpenAPI /api/glyphs: stored byte count differs from remaining capacity. */
    json_literal(json, "{\"packs\":[{\"name\":\"latin\",\"bytes\":4096}],\"free\":61440}");
    json_free(json);
    for (int fault = 0; fault < 6; fault++) {
        reset_case();
        make_pack(pack, 32768);
        glyph_fails = fault == 3;
        receive_fails = fault == 4;
        event_fails = fault == 5;
        size_t size = fault == 0 ? 0 : fault == 1 ? 32769 : fault == 2 ? 1 : 32768;
        result = request_bytes("/api/glyphs", HTTP_POST, NULL, pack, size);
        /* OpenAPI /api/glyphs: invalid length/data/write, interrupted upload and busy host. */
        if (fault == 4) {
            CHECK(result == ESP_FAIL && !response.complete);
        } else if (fault == 5) {
            error("503 Service Unavailable", "Device busy.");
        } else {
            error("400 Bad Request", "Invalid pack.");
        }
        CHECK(stored_pack_size == 0);
        unchanged();
    }
    const char *const missing[] = { NULL, "name=missing", "name=toolongpackname" };
    for (size_t i = 0; i < sizeof missing / sizeof missing[0]; i++) {
        reset_case();
        request("/api/glyphs/remove", HTTP_POST, missing[i], NULL);
        error("404 Not Found", "Not installed.");
        unchanged();
    }
}

static void test_allocations_and_send(void)
{
    static const struct {
        const char    *uri, *query, *body, *status, *problem;
        httpd_method_t method;
    } cases[] = {
        { "/api/log", NULL, NULL, "500 Internal Server Error", NULL, HTTP_GET },
        { "/api/settings", NULL, NULL, "503 Service Unavailable", "Not enough memory.", HTTP_GET },
        { "/api/apps", NULL, NULL, "503 Service Unavailable", "Applications unavailable.", HTTP_GET },
        { "/api/sources", NULL, NULL, "500 Internal Server Error", NULL, HTTP_GET },
        { "/api/apps/settings", "app=beta", "{}", "404 Not Found", "App not found.", HTTP_POST },
        { "/api/catalog", "source=0", NULL, "503 Service Unavailable", "Not enough memory.", HTTP_GET },
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        reset_case();
        alloc_fail_after = 0;
        request(cases[i].uri, cases[i].method, cases[i].query, cases[i].body);
        /* OpenAPI introductions and route descriptions permit framework 500 errors;
         * named lookup/list/settings failures have their documented response. */
        CHECK(allocation_failed);
        if (cases[i].problem != NULL) {
            error(cases[i].status, cases[i].problem);
        } else {
            CHECK_STR(response.status, cases[i].status);
            CHECK_STR(response.type, "text/html");
        }
        unchanged();
    }
    reset_case();
    static uint32_t aligned[1024];
    make_pack((uint8_t *)aligned, sizeof aligned);
    alloc_fail_after = 0;
    request_bytes("/api/glyphs", HTTP_POST, NULL, aligned, sizeof aligned);
    /* specification Heap admission: an upload allocation failure returns the same 503. */
    error("503 Service Unavailable", "Not enough memory.");
    CHECK(allocation_failed && stored_pack_size == 0);
    reset_case();
    alloc_fail_after = 1;
    request("/api/apps/settings", HTTP_POST, "app=beta", "{\"label\":\"new\"}");
    /* OpenAPI /api/apps/settings: absent request body is Invalid request. */
    error("400 Bad Request", "Invalid request.");
    unchanged();
    const char *const streams[] = { "/api/apps", "/api/catalog", "/api/status", "/api/log" };
    for (size_t i = 0; i < sizeof streams / sizeof streams[0]; i++) {
        reset_case();
        send_fails = true;
        esp_err_t result = request_bytes(streams[i], HTTP_GET, "source=0", NULL, 0);
        /* web_util.h and OpenAPI streaming routes: failed transport cannot complete a response. */
        CHECK(result == ESP_FAIL && !response.complete);
        unchanged();
    }
}

static void prepare_json_failure(const char *uri)
{
    reset_case();
    if (strcmp(uri, "/api/apps") == 0) {
        set_initial_setting("language", "ru");
        translation_text = translated_manifest;
        certificate_present = true;
        settings_read(&baseline);
        baseline_writes = nvs_fake_writes();
    }
}

static void test_json_allocations(void)
{
    const char *routes[] = { "/api/settings", "/api/sources", "/api/apps" };
    for (size_t r = 0; r < sizeof routes / sizeof routes[0]; r++) {
        prepare_json_failure(routes[r]);
        request(routes[r], HTTP_GET, NULL, NULL);
        unsigned allocations_count = json_allocations;
        assert(allocations_count > 0 && allocations_count < 4096);
        for (unsigned failure = 0; failure < allocations_count; failure++) {
            prepare_json_failure(routes[r]);
            json_fail_after = (int)failure;
            esp_err_t result = request_bytes(routes[r], HTTP_GET, NULL, NULL, 0);
            /* OpenAPI route errors and web_util.h: JSON construction can be
             * refused before streaming, cut an already started app list, or
             * fall back to English when only a translation cannot be read.
             * web_util.h serialization failure uses the framework 500. */
            CHECK(json_allocation_failed);
            if (result == ESP_FAIL) {
                CHECK(r == 2 && response.started && !response.complete);
                json_t *partial = json_parse(response.body);
                CHECK(partial == NULL);
                json_free(partial);
            } else if (strcmp(response.status, "500 Internal Server Error") == 0) {
                CHECK(response.complete);
                CHECK_STR(response.type, "text/html");
            } else if (strcmp(response.status, "503 Service Unavailable") == 0) {
                error("503 Service Unavailable", r == 2 ? "Applications unavailable." : "Not enough memory.");
            } else {
                CHECK(result == ESP_OK && response.complete && r == 2);
                json_t *apps = response_tree("200 OK");
                CHECK(json_is_array(apps) && json_count(apps) == 2);
                for (int a = 0; a < 2; a++) {
                    const json_t *app = json_at(apps, a);
                    CHECK(json_is_string(json_get(app, "name")));
                    CHECK_STR(json_get(app, "name")->text, a == 0 ? "alpha" : "beta");
                    CHECK(json_is_true(json_get(app, "fullscreen")));
                    const json_t *setting = json_at(json_get(app, "settings"), 0);
                    const json_t *help = json_get(setting, "help");
                    CHECK(json_is_string(help) && (strcmp(help->text, "Translated help") == 0 ||
                                                   strcmp(help->text, "Label help") == 0));
                }
                json_free(apps);
            }
            unchanged();
            same_settings(&baseline);
        }
    }
    static const struct {
        const char *uri, *query, *body;
    } bodies[] = {
        { "/api/settings", NULL, "{\"menu_idle_min\":7}" },
        { "/api/wifi", NULL,
          "{\"ssid\":\"New\",\"password\":\"new-password\",\"tz\":\"UTC0\",\"tz_city\":\"London\"}" },
        { "/api/time", NULL, "{\"tz\":\"MSK-3\",\"tz_city\":\"Moscow\"}" },
        { "/api/clock", NULL, "{\"unix\":1798761600}" },
        { "/api/sources", NULL, "{\"sources\":[\"https://one.example\"]}" },
        { "/api/apps/settings", "app=beta", "{\"label\":\"new\"}" },
        { "/api/apps/install", "app=gamma&source=0", INSTALL_BODY },
    };
    for (size_t i = 0; i < sizeof bodies / sizeof bodies[0]; i++) {
        reset_case();
        /* Count only the request tree's allocation sites, not the later
         * successful response after a committed change. */
        json_fault_active = true;
        json_t *parsed = json_parse(bodies[i].body);
        json_fault_active = false;
        assert(parsed != NULL);
        json_free(parsed);
        unsigned parse_count = json_allocations;
        for (unsigned failure = 0; failure < parse_count; failure++) {
            reset_case();
            json_fail_after = (int)failure;
            request(bodies[i].uri, HTTP_POST, bodies[i].query, bodies[i].body);
            /* OpenAPI request bodies must parse before saving or installing;
             * unavailable input receives the documented route refusal. */
            CHECK(json_allocation_failed);
            error("400 Bad Request", i == 3   ? "Invalid value."
                                     : i == 4 ? "Invalid source URL."
                                              : "Invalid request.");
            unchanged();
            same_settings(&baseline);
            CHECK(installed_name[0] == '\0');
            char value[32];
            CHECK(app_kv_get("beta", "label", value, sizeof value) == 8);
            CHECK_STR(value, "beta-old");
        }
    }
}

/* OpenAPI Settings: each wire key maps to this independently named member.
 * Deliberately do not use appconf_fields(), which is also used by the handler. */
static json_t *expected_settings(const appconf_t *settings)
{
    json_t *json = json_new_object();
#define TEXT_FIELD(field)   json_add_string(json, #field, settings->field)
#define NUMBER_FIELD(field) json_add_number(json, #field, settings->field)
#define BOOL_FIELD(field)   json_add_bool(json, #field, settings->field != 0)
    TEXT_FIELD(device_name);
    TEXT_FIELD(hostname);
    TEXT_FIELD(wifi_ssid);
    TEXT_FIELD(ntp_server);
    TEXT_FIELD(tz);
    TEXT_FIELD(tz_city);
    TEXT_FIELD(default_app);
    TEXT_FIELD(language);
    NUMBER_FIELD(refresh_min_data_s);
    NUMBER_FIELD(refresh_min_button_ms);
    NUMBER_FIELD(refresh_full_every);
    NUMBER_FIELD(refresh_keepalive_h);
    NUMBER_FIELD(font);
    NUMBER_FIELD(log_level);
    NUMBER_FIELD(power_saving);
    NUMBER_FIELD(menu_idle_min);
    BOOL_FIELD(wifi_off);
    BOOL_FIELD(refresh_fast);
    BOOL_FIELD(dither);
    BOOL_FIELD(time_auto);
    BOOL_FIELD(log_enabled);
    BOOL_FIELD(app_auto_update);
    BOOL_FIELD(header_clock);
#undef TEXT_FIELD
#undef NUMBER_FIELD
#undef BOOL_FIELD
    /* appconf.h supported languages; OpenAPI Settings.languages/menu_order. */
    json_add_item(json, "languages",
                  json_parse("[{\"code\":\"en\",\"name\":\"English\"},"
                             "{\"code\":\"ru\",\"name\":\"Russian\"}]"));
    json_add_item(json, "menu_order", json_parse("[\"beta\",\"alpha\"]"));
    return json;
}
static void check_settings_response(const appconf_t *expected)
{
    request("/api/settings", HTTP_GET, NULL, NULL);
    json_t *actual = response_tree("200 OK");
    json_t *wanted = expected_settings(expected);
    same_json(actual, wanted);
    /* OpenAPI Settings: credentials are never disclosed. */
    CHECK(json_get(actual, "wifi_password") == NULL);
    CHECK(strstr(response.body, expected->wifi_password) == NULL || expected->wifi_password[0] == '\0');
    json_free(wanted);
    json_free(actual);
}
static void test_all_settings_fields(void)
{
    /* OpenAPI Settings: all writable keys, distinct values wherever their
     * domains allow. Boolean domains cannot hold seven distinct scalars:
     * one-hot rows below give each key a different observable signature. */
    const char *flags[] = { "refresh_fast", "dither",          "time_auto",
                            "log_enabled",  "app_auto_update", "header_clock" };
    for (size_t selected = 0; selected <= sizeof flags / sizeof flags[0]; selected++) {
        reset_case();
        appconf_t expected = baseline;
        json_t   *body = json_new_object();
        for (size_t i = 0; i < sizeof flags / sizeof flags[0]; i++) {
            json_add_bool(body, flags[i], i == selected);
        }
        expected.refresh_fast = selected == 0;
        expected.dither = selected == 1;
        expected.time_auto = selected == 2;
        expected.log_enabled = selected == 3;
        expected.app_auto_update = selected == 4;
        expected.header_clock = selected == 5;
        char *text = json_print(body);
        request("/api/settings", HTTP_POST, NULL, text);
        saved();
        same_settings(&expected);
        check_settings_response(&expected);
        free(text);
        json_free(body);
    }
    reset_case();
    appconf_t expected = baseline;
    strcpy(expected.device_name, "Second Desk");
    strcpy(expected.hostname, "second-desk");
    strcpy(expected.ntp_server, "second.clock.example");
    strcpy(expected.tz, "ACST-9:30");
    strcpy(expected.tz_city, "Adelaide");
    strcpy(expected.default_app, "reader");
    strcpy(expected.language, "ru");
    expected.refresh_min_data_s = 157;
    expected.refresh_min_button_ms = 359;
    expected.refresh_full_every = 23;
    expected.refresh_keepalive_h = 47;
    expected.menu_idle_min = 13;
    expected.font = 0;
    expected.log_level = 3;
    expected.power_saving = 1;
    request("/api/settings", HTTP_POST, NULL,
            "{\"device_name\":\"Second Desk\",\"ntp_server\":\"second.clock.example\","
            "\"tz\":\"ACST-9:30\",\"tz_city\":\"Adelaide\",\"default_app\":\"reader\",\"language\":\"ru\","
            "\"refresh_min_data_s\":157,\"refresh_min_button_ms\":359,\"refresh_full_every\":23,"
            "\"refresh_keepalive_h\":47,\"menu_idle_min\":13,\"font\":0,\"log_level\":3,\"power_saving\":1}");
    message("200 OK", "ok", "Saved. Restart to apply.");
    same_settings(&expected);
    check_settings_response(&expected);
    reset_case();
    request("/api/wifi", HTTP_POST, NULL, "{\"ssid\":\"\",\"password\":\"\"}");
    message("200 OK", "ok", "Saved. Restarting.");
    expected = baseline;
    expected.wifi_ssid[0] = expected.wifi_password[0] = '\0';
    expected.wifi_off = 1;
    same_settings(&expected);
    check_settings_response(&expected);
}

static void test_complete_status(void)
{
    /* OpenAPI Status plus app_abi.h/m3_area.h: every member's type and value.
     * Each numeric source differs; booleans have independent one-hot rows. */
    for (int selected = 0; selected < 8; selected++) {
        reset_case();
        probation = selected == 0;
        storage_mounted = selected == 1;
        area_available = selected == 2;
        usb_connected = selected == 3;
        signal_known = selected != 4;
        time_known = selected != 5;
        has_panic = selected != 6;
        clock_seconds += 13 * 3600 + 47 * 60;
        request("/api/status", HTTP_GET, NULL, NULL);
        json_t *actual = response_tree("200 OK");
        json_t *expected = json_parse(
            "{\"name\":\"Fixture Desk\",\"firmware\":\"0.2.1\",\"mode\":\"application\","
            "\"ota_protocol\":1,\"partition_table\":9383,\"supported_abis\":[3],\"slot\":\"ota_0\","
            "\"wifi\":\"online\",\"ssid\":\"Bench\",\"address\":\"192.0.2.1\",\"rssi\":-57,"
            "\"tz\":\"NPT-5:45\",\"hostname\":\"fixture-desk\",\"idf\":\"v5.5.5\",\"built\":\"Nov 30 2026\","
            "\"uptime_s\":123,\"free_memory\":100000,\"least_free_memory\":80000,"
            "\"reset_reason\":4,\"last_panic\":\"fault fixture\",\"largest_free_block\":64000,"
            "\"memory_refusals\":5,\"failed_allocations\":17,"
            "\"image_id\":\"0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20\"}");
        json_add_bool(expected, "on_probation", probation);
        json_add_bool(expected, "storage_ok", storage_mounted);
        json_add_bool(expected, "app_area_available", area_available);
        json_add_bool(expected, "usb_host", usb_connected);
        json_add_number(expected, "app_area", M3_AREA_BYTES);
        json_add_number(expected, "app_area_used", area_available ? 1234 : 0);
        json_add_number(expected, "storage_used", storage_mounted ? 8192 : 0);
        json_add_number(expected, "storage_total", storage_mounted ? 655360 : 0);
        CHECK((json_get(actual, "rssi") != NULL) == signal_known);
        CHECK((json_get(actual, "time") != NULL) == time_known);
        CHECK((json_get(actual, "last_panic") != NULL) == has_panic);
        if (!signal_known) {
            json_remove(expected, "rssi");
        }
        if (!has_panic) {
            json_remove(expected, "last_panic");
        }
        if (time_known) {
            check_local_time(json_get(actual, "time"));
        }
        json_remove(actual, "time");
        same_json(actual, expected);
        json_free(actual);
        json_free(expected);
    }
}

static void test_source_allocation_failures(void)
{
    for (int allocation = 0; allocation < 2; allocation++) {
        reset_case();
        assert(settings_save_sources("https://retained-source.example\n") == ESP_OK);
        baseline_writes = nvs_fake_writes();
        alloc_fail_after = allocation;
        request("/api/sources", HTTP_POST, NULL, "{\"sources\":[\"https://replacement-source.example\"]}");
        /* OpenAPI /api/sources: unavailable input is refused, saved sources stay. */
        error("400 Bad Request", "Invalid source URL.");
        CHECK(allocation_failed);
        alloc_fail_after = -1;
        unchanged();
        same_settings(&baseline);
        request("/api/sources", HTTP_GET, NULL, NULL);
        json_t *actual = response_tree("200 OK");
        char    expected[512];
        snprintf(expected, sizeof expected, "{\"sources\":[\"%s\",\"https://retained-source.example\"]}",
                 CATALOG_OFFICIAL_SOURCE);
        json_literal(actual, expected);
        json_free(actual);
    }
    reset_case();
    nvs_fake_put_blob("appkv", "a.retained", "label", "orphan fixture", 14);
    baseline_writes = nvs_fake_writes();
    nvs_fake_faults.iterator_alloc = true;
    request("/api/apps/removed", HTTP_GET, NULL, NULL);
    json_t *actual = response_tree("200 OK");
    /* OpenAPI /api/apps/removed returns up to 16 discoverable retained names.
     * Failed iterator allocation discovers none and never deletes the store. */
    json_literal(actual, "[]");
    CHECK(nvs_fake_iterator_failures() > 0);
    json_free(actual);
    unchanged();
    CHECK(nvs_fake_has("appkv", "a.retained", "label"));
    nvs_fake_faults.iterator_alloc = false;
    request("/api/apps/removed", HTTP_GET, NULL, NULL);
    actual = response_tree("200 OK");
    json_literal(actual, "[\"retained\"]");
    json_free(actual);
}

static bool contains_text(const json_t *node, const char *text)
{
    if (json_is_string(node) && strcmp(node->text, text) == 0) {
        return true;
    }
    const json_t *child;
    json_for_each(child, node)
    {
        if (contains_text(child, text)) {
            return true;
        }
    }
    return false;
}

static void check_fixture_privacy(const json_t *response_json)
{
    /* OpenAPI App.values: secrets and custom links expose presence only.
     * This fixture gives public metadata and private values distinct text,
     * so allowing additional properties must not hide a disclosed value. */
    const char *names[] = { "alpha", "beta" };
    const char *types[] = { "secret", "link" };
    for (size_t app = 0; app < 2; app++) {
        for (size_t field = 0; field < 2; field++) {
            char key[16], value[256] = "";
            snprintf(key, sizeof key, "%c_%s", app == 0 ? 'a' : 'b', types[field]);
            int32_t length = app_kv_get(names[app], key, value, sizeof value - 1);
            if (length > 0) {
                CHECK(!contains_text(response_json, value));
            }
        }
    }
}

static void test_complete_app_fields(void)
{
    /* OpenAPI App/AppSetting: the manifest facts are returned verbatim, each
     * application's stored values stay with its own declaration. Different
     * manifests and one-hot booleans distinguish every forwarding source. */
    for (int flag = 0; flag < 27; flag++) {
        reset_case();
        json_t *expected = json_new_array();
        char   *fixture[2];
        for (int app = 0; app < 2; app++) {
            json_t     *manifest = json_parse(manifests[app]);
            const char *name = app == 0 ? "alpha" : "beta";
            const char *flags[] = { "system", "writes_files", "fullscreen" };
            for (int f = 0; f < 3; f++) {
                json_remove(manifest, flags[f]);
                json_add_bool(manifest, flags[f], flag == app * 3 + f);
            }
            const char *facts[] = { "description", "companion", "hosts",   "polls",
                                    "intents",     "icon",      "settings" };
            for (size_t f = 0; f < sizeof facts / sizeof facts[0]; f++) {
                json_remove(manifest, facts[f]);
            }
            json_add_string(manifest, "description", app == 0 ? "Alpha description" : "Beta description");
            json_add_string(manifest, "companion",
                            app == 0 ? "https://alpha.example/control" : "https://beta.example/page");
            json_add_item(manifest, "hosts",
                          json_parse(app == 0 ? "[\"alpha.example\"]" : "[\"beta.example\"]"));
            json_add_item(manifest, "intents",
                          json_parse(app == 0 ? "[\"started\"]" : "[\"time_changed\",\"network_up\"]"));
            json_add_item(
                manifest, "polls",
                json_parse(app == 0
                               ? "[{\"url\":\"https://alpha.example/"
                                 "feed\",\"every\":73,\"method\":\"POST\",\"body\":\"alpha-body\","
                                 "\"headers\":{\"X-Alpha\":\"alpha-header\"},\"pick\":[\"alpha.path\"]}]"
                               : "[{\"url\":\"https://beta.example/"
                                 "events\",\"every\":139,\"method\":\"PUT\",\"body\":\"beta-body\","
                                 "\"headers\":{\"X-Beta\":\"beta-header\"},\"pick\":[\"beta.result\"]}]"));
            json_t *icon = json_new_array();
            for (int row = 0; row < 11; row++) {
                char pixels[12];
                for (int col = 0; col < 11; col++) {
                    pixels[col] = ((row + 1 + 11 * app) & (1 << col)) ? '#' : '.';
                }
                pixels[11] = '\0';
                json_array_add(icon, json_new_string(pixels));
            }
            json_add_item(manifest, "icon", icon);
            json_t     *settings = json_new_array();
            json_t     *values = json_new_object();
            const char *types[] = { "text", "secret", "number", "choice", "toggle", "url", "link", "list" };
            for (size_t field = 0; field < sizeof types / sizeof types[0]; field++) {
                char key[16], title[48], help[48], value[128];
                snprintf(key, sizeof key, "%c_%s", app == 0 ? 'a' : 'b', types[field]);
                snprintf(title, sizeof title, "%s title %zu", name, field);
                snprintf(help, sizeof help, "%s help %zu", name, field);
                snprintf(value, sizeof value, "%s stored %zu", name, field);
                if (field == 2) {
                    snprintf(value, sizeof value, "%d", app == 0 ? 167 : 283);
                }
                if (field == 3) {
                    snprintf(value, sizeof value, "%s-selected", name);
                }
                if (field == 4) {
                    snprintf(value, sizeof value, "%d", app);
                }
                if (field == 5) {
                    snprintf(value, sizeof value, "https://%s-destination.example", name);
                }
                if (field == 6) {
                    snprintf(value, sizeof value, "https://%s-link.example/entry", name);
                }
                if (field == 7) {
                    snprintf(value, sizeof value, "%s-first\n%s-second", name, name);
                }
                json_t *setting = json_new_object();
                json_add_string(setting, "key", key);
                json_add_string(setting, "title", title);
                json_add_string(setting, "help", help);
                json_add_string(setting, "type", types[field]);
                json_add_bool(setting, "hidden", 6 + app * 8 + (int)field == flag);
                /* OpenAPI AppSetting defaults are separate from stored values. */
                if (field == 0 || field == 2 || field == 4 || field == 5) {
                    char fallback[96];
                    snprintf(fallback, sizeof fallback, "%s default %zu", name, field);
                    if (field == 2) {
                        snprintf(fallback, sizeof fallback, "%d", app == 0 ? 547 : 659);
                    }
                    if (field == 4) {
                        snprintf(fallback, sizeof fallback, "%d", 1 - app);
                    }
                    if (field == 5) {
                        snprintf(fallback, sizeof fallback, "https://%s-default.example", name);
                    }
                    json_add_string(setting, "default", fallback);
                }
                if (field == 7) {
                    char defaults[160];
                    snprintf(defaults, sizeof defaults, "[\"%s default first\",\"%s default second\"]", name,
                             name);
                    json_add_item(setting, "default", json_parse(defaults));
                }
                if (field == 3) {
                    json_t *options = json_new_array();
                    json_array_add(options, json_new_string(value));
                    char other[48];
                    snprintf(other, sizeof other, "%s-alternate", name);
                    json_array_add(options, json_new_string(other));
                    json_add_item(setting, "options", options);
                    json_add_string(setting, "default", other);
                }
                json_array_add(settings, setting);
                nvs_fake_put_blob("appkv", app == 0 ? "a.alpha" : "a.beta", key, value, strlen(value));
                if (field == 1 || field == 6) {
                    /* OpenAPI: secrets and custom links are presence flags. */
                    if (flag == 22 + app * 2 + (field == 6 ? 1 : 0)) {
                        json_add_bool(values, key, true);
                    } else {
                        nvs_handle_t handle;
                        assert(nvs_open_from_partition("appkv", app == 0 ? "a.alpha" : "a.beta",
                                                       NVS_READWRITE, &handle) == ESP_OK);
                        assert(nvs_erase_key(handle, key) == ESP_OK);
                        nvs_close(handle);
                        json_add_bool(values, key, false);
                    }
                } else {
                    json_add_string(values, key, value);
                }
            }
            json_add_item(manifest, "settings", settings);
            json_t *polls = json_get(manifest, "polls");
            for (int poll = 0; poll < 4; poll++) {
                json_t *entry = poll == 0 ? json_at(polls, 0) : json_new_object();
                if (poll != 0) {
                    char url[96], body[64];
                    snprintf(url, sizeof url, "https://%s.example/poll-%d", name, poll);
                    snprintf(body, sizeof body, "%s poll body %d", name, poll);
                    json_add_string(entry, "url", url);
                    json_add_string(entry, "method", poll == 1 ? "PATCH" : poll == 2 ? "DELETE" : "PROPFIND");
                    json_add_string(entry, "body", body);
                    json_add_number(entry, "every", 211 + app * 101 + poll * 17);
                    json_array_add(polls, entry);
                }
                char each[16], prefix[16];
                snprintf(each, sizeof each, "%c_list", app == 0 ? 'a' : 'b');
                snprintf(prefix, sizeof prefix, "%c_prefix_%d", app == 0 ? 'a' : 'b', poll);
                json_add_string(entry, "each", each);
                json_add_string(entry, "prefix", prefix);
                json_add_string(entry, "format", poll == 0 ? "json" : poll == 1 ? "xml" : "raw");
            }
            fixture[app] = json_print(manifest);
            manifest_override[app] = fixture[app];
            assert(app_manifest_parse(fixture[app], &installed[app]) == APP_MANIFEST_OK);
            json_remove(manifest, "abi");
            json_add_item(manifest, "values", values);
            json_array_add(expected, manifest);
        }
        request("/api/apps", HTTP_GET, NULL, NULL);
        json_t *actual = response_tree("200 OK");
        same_json(actual, expected);
        check_fixture_privacy(actual);
        json_free(actual);
        for (int app = 0; app < 2; app++) {
            /* OpenAPI /api/apps/settings: every submitted field belongs to
             * this application, including hidden declarations and secrets. */
            json_t     *body = json_new_object();
            json_t     *values = json_get(json_at(expected, app), "values");
            const char *keys[] = { "text", "secret", "number", "choice", "toggle", "url", "link", "list" };
            const char *name = app == 0 ? "alpha" : "beta";
            for (size_t field = 0; field < sizeof keys / sizeof keys[0]; field++) {
                char key[16], value[128];
                snprintf(key, sizeof key, "%c_%s", app == 0 ? 'a' : 'b', keys[field]);
                snprintf(value, sizeof value, "%s replacement %zu", name, field);
                if (field == 2) {
                    snprintf(value, sizeof value, "%d", app == 0 ? 379 : 491);
                }
                if (field == 3) {
                    snprintf(value, sizeof value, "%s-alternate", name);
                }
                if (field == 4) {
                    snprintf(value, sizeof value, "%d", 1 - app);
                }
                if (field == 5) {
                    snprintf(value, sizeof value, "https://%s-new.example", name);
                }
                if (field == 6) {
                    snprintf(value, sizeof value, "https://%s-new-link.example/path", name);
                }
                if (field == 7) {
                    snprintf(value, sizeof value, "%s-new-first\n%s-new-second", name, name);
                }
                json_add_string(body, key, value);
                json_remove(values, key);
                if (field == 1 || field == 6) {
                    json_add_bool(values, key, true);
                } else {
                    json_add_string(values, key, value);
                }
            }
            char *text = json_print(body);
            request("/api/apps/settings", HTTP_POST, app == 0 ? "app=alpha" : "app=beta", text);
            saved();
            const json_t *field;
            json_for_each(field, body)
            {
                char stored[256] = "";
                CHECK(app_kv_get(name, field->name, stored, sizeof stored) == (int)strlen(field->text));
                CHECK_STR(stored, field->text);
            }
            free(text);
            json_free(body);
            request("/api/apps", HTTP_GET, NULL, NULL);
            actual = response_tree("200 OK");
            same_json(actual, expected);
            check_fixture_privacy(actual);
            json_free(actual);
        }
        json_free(expected);
        for (int app = 0; app < 2; app++) {
            manifest_override[app] = NULL;
            free(fixture[app]);
        }
    }
}

static void test_place_fields(void)
{
    reset_case();
    json_t *expected = json_new_array();
    char   *fixtures[2];
    for (int app = 0; app < 2; app++) {
        /* OpenAPI AppSetting: place coordinates name two distinct stored
         * number keys; the eight-setting limit needs a separate fixture. */
        json_t *manifest = json_parse(manifests[app]);
        json_t *settings = json_new_array();
        json_t *values = json_new_object();
        char    latitude[16], longitude[16], place_key[16];
        snprintf(latitude, sizeof latitude, "%c_latitude", app == 0 ? 'a' : 'b');
        snprintf(longitude, sizeof longitude, "%c_longitude", app == 0 ? 'a' : 'b');
        snprintf(place_key, sizeof place_key, "%c_place", app == 0 ? 'a' : 'b');
        json_t *place = json_new_object();
        json_add_string(place, "key", place_key);
        json_add_string(place, "title", app == 0 ? "Alpha place" : "Beta place");
        json_add_string(place, "help", app == 0 ? "Alpha location help" : "Beta location help");
        json_add_string(place, "type", "place");
        json_add_string(place, "latitude", latitude);
        json_add_string(place, "longitude", longitude);
        json_array_add(settings, place);
        const char *coordinates[] = { app == 0 ? "12.34" : "-23.45", app == 0 ? "56.78" : "-67.89" };
        for (int axis = 0; axis < 2; axis++) {
            const char *key = axis == 0 ? latitude : longitude;
            json_t     *coordinate = json_new_object();
            json_add_string(coordinate, "key", key);
            char title[64];
            snprintf(title, sizeof title, "Coordinate title %s", key);
            json_add_string(coordinate, "title", title);
            json_add_string(coordinate, "type", "number");
            json_array_add(settings, coordinate);
            nvs_fake_put_blob("appkv", app == 0 ? "a.alpha" : "a.beta", key, coordinates[axis],
                              strlen(coordinates[axis]));
            json_add_string(values, key, coordinates[axis]);
        }

        json_remove(manifest, "settings");
        json_add_item(manifest, "settings", settings);
        fixtures[app] = json_print(manifest);
        manifest_override[app] = fixtures[app];
        assert(app_manifest_parse(fixtures[app], &installed[app]) == APP_MANIFEST_OK);
        json_remove(manifest, "abi");
        json_add_item(manifest, "values", values);
        json_array_add(expected, manifest);
    }
    request("/api/apps", HTTP_GET, NULL, NULL);
    json_t *actual = response_tree("200 OK");
    same_json(actual, expected);
    json_free(actual);
    for (int app = 0; app < 2; app++) {
        const char *latitude = app == 0 ? "-34.56" : "45.67";
        const char *longitude = app == 0 ? "78.91" : "-89.12";
        json_t     *body = json_new_object();
        char        lat_key[16], lon_key[16];
        snprintf(lat_key, sizeof lat_key, "%c_latitude", app == 0 ? 'a' : 'b');
        snprintf(lon_key, sizeof lon_key, "%c_longitude", app == 0 ? 'a' : 'b');
        json_add_string(body, lat_key, latitude);
        json_add_string(body, lon_key, longitude);
        char *text = json_print(body);
        request("/api/apps/settings", HTTP_POST, app == 0 ? "app=alpha" : "app=beta", text);
        saved();
        free(text);
        json_free(body);
        json_t *values = json_get(json_at(expected, app), "values");
        json_remove(values, lat_key);
        json_remove(values, lon_key);
        json_add_string(values, lat_key, latitude);
        json_add_string(values, lon_key, longitude);
        request("/api/apps", HTTP_GET, NULL, NULL);
        actual = response_tree("200 OK");
        same_json(actual, expected);
        json_free(actual);
    }
    json_free(expected);
    for (int app = 0; app < 2; app++) {
        manifest_override[app] = NULL;
        free(fixtures[app]);
    }
}

static void test_complete_translations(void)
{
    for (int read_failure = 0; read_failure < 2; read_failure++) {
        reset_case();
        set_initial_setting("language", "ru");
        json_t *expected = json_new_array();
        char   *translations[2];
        for (int app = 0; app < 2; app++) {
            /* OpenAPI App/AppSetting: translated description, title, help and
             * choice labels belong to this application; option values stay. */
            const char *name = app == 0 ? "Alpha" : "Beta";
            json_t     *manifest = json_parse(manifests[app]);
            json_t     *translated = json_new_object();
            json_t     *settings = json_new_object();
            char        description[64];
            snprintf(description, sizeof description, "%s translated description", name);
            json_add_string(translated, "description", description);
            json_remove(manifest, "description");
            json_add_string(manifest, "description", description);
            const char *keys[] = { "label", "style" };
            for (int field = 0; field < 2; field++) {
                json_t *words = json_new_object();
                json_t *setting = json_at(json_get(manifest, "settings"), field == 0 ? 0 : 4);
                char    title[64], help[64];
                snprintf(title, sizeof title, "%s translated %s title", name, keys[field]);
                snprintf(help, sizeof help, "%s translated %s help", name, keys[field]);
                json_add_string(words, "title", title);
                json_add_string(words, "help", help);
                json_remove(setting, "title");
                json_remove(setting, "help");
                json_add_string(setting, "title", title);
                json_add_string(setting, "help", help);
                if (field == 1) {
                    json_t     *options = json_new_object(), *labels = json_new_array();
                    const char *values[] = { "plain", "bold" };
                    for (int option = 0; option < 2; option++) {
                        char label[64];
                        snprintf(label, sizeof label, "%s translated %s option", name, values[option]);
                        json_add_string(options, values[option], label);
                        json_array_add(labels, json_new_string(label));
                    }
                    json_add_item(words, "options", options);
                    json_add_item(setting, "labels", labels);
                }
                json_add_item(settings, keys[field], words);
            }
            json_add_item(translated, "settings", settings);
            translations[app] = json_print(translated);
            translation_override[app] = translations[app];
            json_free(translated);
            json_remove(manifest, "abi");
            json_t *values = json_parse(
                app == 0 ? "{\"label\":\"alpha-old\",\"token\":false}"
                         : "{\"label\":\"beta-old\",\"token\":true,\"server\":\"https://old.example\"}");
            if (read_failure) {
                /* OpenAPI App.values: unavailable ordinary values are omitted;
                 * the corresponding declaration alone gets unavailable:true. */
                json_remove(values, "label");
                json_add_bool(json_at(json_get(manifest, "settings"), 0), "unavailable", true);
            }
            json_add_item(manifest, "values", values);
            json_array_add(expected, manifest);
        }
        failed_read_key = read_failure ? "label" : NULL;
        request("/api/apps", HTTP_GET, NULL, NULL);
        json_t *actual = response_tree("200 OK");
        same_json(actual, expected);
        json_free(actual);
        json_free(expected);
        for (int app = 0; app < 2; app++) {
            translation_override[app] = NULL;
            free(translations[app]);
        }
    }
}

static void test_distinct_trusts(void)
{
    reset_case();
    certificate_present = distinct_certificates = true;
    request("/api/apps", HTTP_GET, NULL, NULL);
    json_t *actual = response_tree("200 OK");
    json_t *expected = json_new_array();
    for (int app = 0; app < 2; app++) {
        /* OpenAPI App.trusts: each authority identifies the certificate in
         * this application's files. A full subject DN is also acceptable. */
        const char *authority = app == 0 ? "Distinct request fixture CA" : "NumericString regression CA";
        json_t     *trusts = json_get(json_at(actual, app), "trusts");
        CHECK(json_is_array(trusts) && json_count(trusts) == 1);
        CHECK(json_is_string(json_at(trusts, 0)));
        CHECK(strstr(json_string_value(json_at(trusts, 0)), authority) != NULL);
        json_t *manifest = json_parse(manifests[app]);
        json_remove(manifest, "abi");
        json_add_item(
            manifest, "values",
            json_parse(app == 0
                           ? "{\"label\":\"alpha-old\",\"token\":false}"
                           : "{\"label\":\"beta-old\",\"token\":true,\"server\":\"https://old.example\"}"));
        /* The authority's identity was checked above without mandating a DN
         * rendering; compare every remaining field against its own fixture. */
        json_remove(json_at(actual, app), "trusts");
        json_array_add(expected, manifest);
    }
    same_json(actual, expected);
    json_free(actual);
    json_free(expected);
}

static void test_network_field_isolation(void)
{
    reset_case();
    appconf_t expected = baseline;
    strcpy(expected.wifi_ssid, "Distinct Network");
    strcpy(expected.wifi_password, "distinct-password");
    strcpy(expected.tz, "ACST-9:30");
    strcpy(expected.tz_city, "Darwin");
    /* OpenAPI /api/wifi and Settings: each field goes to its own setting;
     * the remainder, including the device name and sources, stays intact. */
    request("/api/wifi", HTTP_POST, NULL,
            "{\"ssid\":\"Distinct Network\",\"password\":\"distinct-password\","
            "\"tz\":\"ACST-9:30\",\"tz_city\":\"Darwin\",\"city\":\"Wrong City\"}");
    message("200 OK", "ok", "Saved. Restarting.");
    same_settings(&expected);
    check_settings_response(&expected);
    reset_case();
    expected = baseline;
    strcpy(expected.tz, "CHAST-12:45");
    strcpy(expected.tz_city, "Chatham");
    /* OpenAPI /api/time: only the zone and its city change. */
    request("/api/time", HTTP_POST, NULL,
            "{\"tz\":\"CHAST-12:45\",\"tz_city\":\"Chatham\",\"city\":\"Other City\"}");
    saved();
    same_settings(&expected);
    check_settings_response(&expected);
}

static void test_multiple_glyphs(void)
{
    reset_case();
    make_pack(stored_pack, 4096);
    stored_pack_size = 4096;
    strcpy(extra_pack.name, "cyrillic");
    extra_pack.bytes = 8192;
    /* OpenAPI /api/glyphs: each pack has its own name and byte count. */
    request("/api/glyphs", HTTP_GET, NULL, NULL);
    json_t *actual = response_tree("200 OK");
    json_literal(actual, "{\"packs\":[{\"name\":\"latin\",\"bytes\":4096},"
                         "{\"name\":\"cyrillic\",\"bytes\":8192}],\"free\":53248}");
    json_free(actual);
    request("/api/glyphs/remove", HTTP_POST, "name=cyrillic", NULL);
    message("200 OK", "ok", "Removed.");
    request("/api/glyphs", HTTP_GET, NULL, NULL);
    actual = response_tree("200 OK");
    json_literal(actual, "{\"packs\":[{\"name\":\"latin\",\"bytes\":4096}],\"free\":61440}");
    json_free(actual);
}

static void test_dispatcher(void)
{
    /* specification.md Memory and Web UI; OpenAPI introduction and paths:
     * admission is observed through the dispatcher for every declared route.
     * The independent table names only the routes that require page/pack
     * memory or wait off the server task; every route protects its Origin. */
    for (size_t table = 0; table < 2; table++) {
        const web_route_t *routes = table == 0 ? WEB_DEVICE_ROUTES : WEB_APPS_ROUTES;
        size_t             count = table == 0 ? WEB_DEVICE_ROUTE_COUNT : WEB_APPS_ROUTE_COUNT;
        for (size_t i = 0; i < count; i++) {
            const char *uri = routes[i].uri;
            bool        glyph_upload = strcmp(uri, "/api/glyphs") == 0 && routes[i].method == HTTP_POST;
            bool        page = strcmp(uri, "/api/log") == 0 || strcmp(uri, "/api/apps") == 0 ||
                               strcmp(uri, "/api/wifi/scan") == 0 || strcmp(uri, "/api/catalog") == 0 ||
                               strcmp(uri, "/api/apps/install") == 0;
            bool        waits = strcmp(uri, "/api/wifi") == 0 || strcmp(uri, "/api/wifi/scan") == 0 ||
                                strcmp(uri, "/api/reset") == 0 || strcmp(uri, "/api/catalog") == 0 ||
                                strcmp(uri, "/api/apps/install") == 0;
            reset_case();
            request_origin = "https://foreign.example";
            request(uri, routes[i].method, "app=beta&source=0", "{}");
            CHECK_STR(response.status, "403 Forbidden");
            CHECK_STR(response.body, "Forbidden.");
            CHECK(!async_started && input_at == 0);
            unchanged();
            for (int limited = 0; limited < 2; limited++) {
                reset_case();
                admission_free = limited == 0 ? 0 : 100000;
                admission_block = limited == 1 ? 0 : 64000;
                request(uri, routes[i].method, "app=beta&source=0", "{}");
                if (page || glyph_upload) {
                    error("503 Service Unavailable", "Not enough memory.");
                    CHECK(admission_refusals == 1 && input_at == 0 && !async_started);
                    unchanged();
                } else {
                    CHECK(admission_refusals == 0);
                    CHECK(async_started == waits);
                }
            }
            reset_case();
            request(uri, routes[i].method, "app=beta&source=0", "{}");
            CHECK(async_started == waits);
            if (waits) {
                reset_case();
                /* specification.md Memory: one waiting request at a time;
                 * a pre-existing worker remains owned when another is refused. */
                atomic_store(&s_is_waiting, true);
                request(uri, routes[i].method, "app=beta&source=0", "{}");
                error("503 Service Unavailable", "Device busy.");
                CHECK(!async_started && input_at == 0);
                unchanged();
                request("/api/status", HTTP_GET, NULL, NULL);
                CHECK_STR(response.status, "200 OK");
                atomic_store(&s_is_waiting, false);
                for (int failure = 0; failure < 2; failure++) {
                    reset_case();
                    async_fails = failure == 0;
                    task_fails = failure == 1;
                    request(uri, routes[i].method, "app=beta&source=0", "{}");
                    error("503 Service Unavailable", "Not enough memory.");
                    CHECK(input_at == 0);
                    unchanged();
                }
            }
        }
    }
}

static void check_catalog_prefix(void)
{
    /* OpenAPI /api/catalog: the source body is forwarded unchanged. */
    CHECK_STR(response.status, "200 OK");
    CHECK_STR(response.type, "application/json");
    CHECK(response.size <= catalog_length);
    if (response.size <= catalog_length) {
        CHECK(memcmp(response.body, catalog_payload, response.size) == 0);
    }
}

static void test_catalog_pieces(void)
{
    reset_case();
    request("/api/catalog", HTTP_GET, "source=0", NULL);
    unsigned calls = send_calls;
    CHECK(response.size == catalog_length && response.complete);
    check_catalog_prefix();
    /* Fail each observed transport operation, without prescribing how the
     * handler segments the bytes. Completion is a separate send too. */
    for (unsigned failure = 0; failure < calls; failure++) {
        reset_case();
        send_fail_after = (int)failure;
        CHECK(request_bytes("/api/catalog", HTTP_GET, "source=0", NULL, 0) == ESP_FAIL);
        CHECK(!response.complete);
        check_catalog_prefix();
        unchanged();
        send_fail_after = -1;
        request("/api/catalog", HTTP_GET, "source=0", NULL);
        CHECK(response.size == catalog_length && response.complete && async_completed);
        check_catalog_prefix();
    }
    reset_case();
    fetch_cut = true;
    CHECK(request_bytes("/api/catalog", HTTP_GET, "source=0", NULL, 0) == ESP_FAIL);
    CHECK(response.size > 0 && response.size < catalog_length && !response.complete);
    check_catalog_prefix();
    unchanged();

    /* specification.md Applications: catalog indices up to 512 KiB.
     * OpenAPI /api/catalog: upstream and downstream interruptions leave an
     * incomplete byte prefix; neither may manufacture successful completion. */
    static uint8_t large[512 * 1024 + 1];
    for (size_t i = 0; i < sizeof large; i++) {
        large[i] = (uint8_t)('A' + i % 26);
    }
    large[0] = '"';
    for (int scenario = 0; scenario < 4; scenario++) {
        reset_case();
        catalog_payload = large;
        catalog_length = sizeof large - (scenario == 1 ? 0 : 1);
        large[sizeof large - 2] = 'Z';
        large[catalog_length - 1] = '"';
        catalog_piece = 4093;
        fetch_cut = scenario == 2;
        send_fail_after = scenario == 3 ? 7 : -1;
        esp_err_t result = request_bytes("/api/catalog", HTTP_GET, "source=0", NULL, 0);
        check_catalog_prefix();
        if (scenario == 0) {
            CHECK(result == ESP_OK && response.complete && response.size == catalog_length);
        } else {
            CHECK(result == ESP_FAIL && !response.complete && response.size < catalog_length);
        }
        unchanged();
    }
}

static void test_log_cursors(void)
{
    /* OpenAPI /api/log: since is the previous unsigned byte cursor, including
     * wrap. Retained bytes are all returned when the gap exceeds the ring. */
    const struct {
        uint32_t end, since;
        size_t   fresh;
    } cases[] = { { 70000, 4464, 4096 },
                  { 70001, 4464, 4096 },
                  { 3, UINT32_MAX - 3, 7 },
                  { 3, UINT32_MAX - 65532, 4096 },
                  { UINT32_MAX, UINT32_MAX - 5, 5 },
                  { 0, UINT32_MAX, 1 },
                  { 0, 0, 0 } };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        reset_case();
        for (size_t byte = 0; byte < 4096; byte++) {
            log_text[byte] = (char)('!' + byte % 90);
        }
        log_text[4096] = '\0';
        log_end = cases[i].end;
        char query[48], end[16];
        snprintf(query, sizeof query, "since=%" PRIu32, cases[i].since);
        snprintf(end, sizeof end, "%" PRIu32, cases[i].end);
        request("/api/log", HTTP_GET, query, NULL);
        CHECK_STR(response.status, "200 OK");
        CHECK_STR(response.log_end, end);
        CHECK(response.log_boot[0] != '\0' &&
              strspn(response.log_boot, "0123456789") == strlen(response.log_boot));
        CHECK(response.size == cases[i].fresh);
        CHECK(memcmp(response.body, log_text + 4096 - cases[i].fresh, cases[i].fresh) == 0);
        unchanged();
    }
}

static void test_scan_field_isolation(void)
{
    /* OpenAPI /api/wifi/scan: every network owns its SSID, RSSI and security
     * flag. One-hot rows distinguish all sixteen boolean sources. */
    for (int selected = 0; selected <= 16; selected++) {
        reset_case();
        secured_network = selected;
        request("/api/wifi/scan", HTTP_POST, NULL, NULL);
        json_t *actual = response_tree("200 OK");
        json_t *expected = json_new_object(), *networks = json_new_array();
        for (int network = 0; network < 16; network++) {
            json_t *entry = json_new_object();
            char    ssid[32];
            snprintf(ssid, sizeof ssid, "Network-%02d", network);
            json_add_string(entry, "ssid", ssid);
            json_add_number(entry, "rssi", -30 - network);
            json_add_bool(entry, "secured", network == selected);
            json_array_add(networks, entry);
        }
        json_add_item(expected, "networks", networks);
        same_json(actual, expected);
        json_free(actual);
        json_free(expected);
        unchanged();
    }
}

static void test_lookup_failures(void)
{
    /* OpenAPI /api/catalog and /api/apps/install: an unresolved source is
     * refused without fetching/installing. The worker has its own allocation. */
    const char *routes[] = { "/api/catalog", "/api/apps/install" };
    for (size_t i = 0; i < sizeof routes / sizeof routes[0]; i++) {
        reset_case();
        alloc_fail_after = 1;
        request(routes[i], i == 0 ? HTTP_GET : HTTP_POST, "app=gamma&source=0", INSTALL_BODY);
        error(i == 0 ? "404 Not Found" : "400 Bad Request",
              i == 0 ? "Source not found." : "Invalid request.");
        CHECK(allocation_failed && installed_name[0] == '\0' && fetched_url[0] == '\0');
        unchanged();
    }
    reset_case();
    set_initial_setting("language", "ru");
    translation_text = translated_manifest;
    file_size_fails = true;
    request("/api/apps", HTTP_GET, NULL, NULL);
    json_t *actual = response_tree("200 OK");
    /* app_store.h/read_translation and OpenAPI App: an unavailable translation
     * retains the English declarations and every application's own values. */
    json_t *expected = json_new_array();
    for (int app = 0; app < 2; app++) {
        json_t *manifest = json_parse(manifests[app]);
        json_remove(manifest, "abi");
        json_add_item(
            manifest, "values",
            json_parse(app == 0
                           ? "{\"label\":\"alpha-old\",\"token\":false}"
                           : "{\"label\":\"beta-old\",\"token\":true,\"server\":\"https://old.example\"}"));
        json_array_add(expected, manifest);
    }
    same_json(actual, expected);
    json_free(actual);
    json_free(expected);
}

static void test_install_boundaries(void)
{
    /* OpenAPI /api/apps/install files: 49152-byte module, 8192-byte manifest,
     * at most eight files. The valid side is passed intact to the installer. */
    for (int boundary = 0; boundary < 3; boundary++) {
        for (int beyond = 0; beyond < 2; beyond++) {
            reset_case();
            json_t *body = json_parse(INSTALL_BODY);
            json_t *files = json_get(body, "files");
            if (boundary < 2) {
                json_t *file = json_at(files, boundary);
                json_remove(file, "size");
                json_add_number(file, "size", (boundary == 0 ? 49152 : 8192) + beyond);
            } else {
                json_t *manifest = files->child->next;
                files->child->next = NULL;
                for (int file = 0; file < 6 + beyond; file++) {
                    json_t *entry = json_new_object();
                    char    name[24], hash[65];
                    snprintf(name, sizeof name, "data%d.txt", file);
                    memset(hash, '1' + file, sizeof hash - 1);
                    hash[sizeof hash - 1] = '\0';
                    json_add_string(entry, "name", name);
                    json_add_number(entry, "size", 71 + file * 19);
                    json_add_string(entry, "sha256", hash);
                    json_array_add(files, entry);
                }
                json_array_add(files, manifest);
            }
            char *text = json_print(body);
            request("/api/apps/install", HTTP_POST, "app=gamma&source=0", text);
            if (beyond) {
                error("400 Bad Request", "Invalid request.");
                CHECK(installed_name[0] == '\0');
                unchanged();
            } else {
                message("200 OK", "ok", "Installed.");
                json_t *passed = json_parse(installed_files);
                same_json(passed, files);
                json_free(passed);
            }
            free(text);
            json_free(body);
        }
    }
}

static void test_erase_failures(void)
{
    for (int failed = 0; failed < 2; failed++) {
        reset_case();
        nvs_fake_faults.erase_key = failed ? ESP_FAIL : ESP_OK;
        request("/api/apps/settings", HTTP_POST, "app=beta", "{\"token\":\"\"}");
        /* OpenAPI AppSetting/POST settings: empty secret deletes it;
         * storage failure reports failure and leaves this single value. */
        if (failed) {
            error("500 Internal Server Error", "Storage error.");
        } else {
            saved();
        }
        CHECK(nvs_fake_has("appkv", "a.beta", "token") == (failed != 0));
        CHECK(nvs_fake_has("appkv", "a.alpha", "label"));
        nvs_fake_faults.erase_key = ESP_OK;
        request("/api/apps/settings", HTTP_POST, "app=beta", "{\"token\":\"\"}");
        saved();
        CHECK(!nvs_fake_has("appkv", "a.beta", "token"));
    }
    reset_case();
    nvs_fake_faults.erase_all = ESP_FAIL;
    request("/api/apps/remove", HTTP_POST, "app=beta&forget=1", NULL);
    /* app_kv.h app_kv_erase is best effort (void). Failed NVS erasure must
     * not manufacture deletion or touch another application's namespace. */
    message("200 OK", "ok", "Removed.");
    CHECK(!files_present[1] && files_present[0]);
    CHECK(nvs_fake_has("appkv", "a.beta", "token"));
    CHECK(nvs_fake_has("appkv", "a.alpha", "label"));
}

/* Opt-in reproductions are deliberately outside the normal build. They retain the
 * documented expectation instead of blessing a firmware/documentation mismatch. */
#ifdef WEB_REQUEST_FINDINGS
static void test_findings(void)
{
    reset_case();
    request("/api/settings", HTTP_POST, NULL, "[]");
    /* OpenAPI Settings requires an object; an array is not a settings request. */
    CHECK_STR(response.status, "400 Bad Request");
    unchanged();

    reset_case();
    char body[sizeof INSTALL_BODY + 64];
    snprintf(body, sizeof body, "{\"approved_authorities\":0.5,%s", &INSTALL_BODY[1]);
    request("/api/apps/install", HTTP_POST, "app=gamma&source=0", body);
    /* OpenAPI /api/apps/install: approved_authorities is an integer, not fractional. */
    CHECK_STR(response.status, "400 Bad Request");
    CHECK(installed_name[0] == '\0');

    reset_case();
    request("/api/catalog", HTTP_GET, "source=nonsense", NULL);
    /* OpenAPI /api/catalog: source is an integer index, not arbitrary text. */
    CHECK_STR(response.status, "404 Not Found");
    CHECK(fetched_url[0] == '\0');

    for (int writes = 1; writes <= 5; writes += 4) {
        reset_case();
        nvs_fake_faults.sets_before_full = baseline_writes + writes;
        request("/api/settings", HTTP_POST, NULL, "{\"device_name\":\"Partial save\",\"menu_idle_min\":7}");
        error("500 Internal Server Error", "Storage error.");
        CHECK(nvs_fake_writes() == baseline_writes + writes);
        nvs_fake_faults.sets_before_full = -1;
        /* settings.h settings_change: a later failed write must not persist an
         * earlier changed field when the complete save reports failure. */
        same_settings(&baseline);
    }
}
#endif

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    /* OpenAPI local time: deliberately use a non-hour, non-UTC zone. */
    assert(setenv("TZ", "NPT-5:45", 1) == 0);
    tzset();
    settings_watch(settings_watched);
    void (*const cases[])(void) = { test_scan_field_isolation,
                                    test_log_cursors,
                                    test_lookup_failures,
                                    test_install_boundaries,
                                    test_network_field_isolation,
                                    test_multiple_glyphs,
                                    test_dispatcher,
                                    test_catalog_pieces,
                                    test_erase_failures,
                                    test_distinct_trusts,
                                    test_complete_translations,
                                    test_place_fields,
                                    test_complete_app_fields,
                                    test_all_settings_fields,
                                    test_complete_status,
                                    test_source_allocation_failures,
                                    test_settings,
                                    test_setting_ranges,
                                    test_wifi_time,
                                    test_wifi_boundaries,
                                    test_clock,
                                    test_body_limits,
                                    test_busy_and_storage,
                                    test_confirm_and_stop,
                                    test_app_settings,
                                    test_app_queries_remove,
                                    test_order,
                                    test_storage_reads_and_partial_saves,
                                    test_lists,
                                    test_certificate_list,
                                    test_sources_catalog,
                                    test_install,
                                    test_install_refusals,
                                    test_authority_refusals,
                                    test_status_log_scan,
                                    test_glyphs,
                                    test_allocations_and_send,
                                    test_json_allocations };
    size_t count = sizeof cases / sizeof cases[0];
    size_t offset = argc > 1 ? (size_t)strtoul(argv[1], NULL, 10) % count : 0;
    for (size_t i = 0; i < count; i++) {
        cases[(offset + i) % count]();
    }
    /* OpenAPI paths: every member of both route tables has been exercised. */
    for (size_t i = 0; i < WEB_DEVICE_ROUTE_COUNT; i++) {
        CHECK(device_covered[i]);
    }
    for (size_t i = 0; i < WEB_APPS_ROUTE_COUNT; i++) {
        CHECK(apps_covered[i]);
    }
#ifdef WEB_REQUEST_FINDINGS
    test_findings();
#endif
    reset_case();
    nvs_fake_reset();
    REPORT();
}
