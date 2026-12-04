/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * Test fixture: test_app.c loads it into a real interpreter and reads the result off the
 * pixels. Each row answers one question about the host API.
 */
#include "app_alloc.h"

APP_ALLOC_ARENA(4093);
#include "app_values.h"
#include "host_api.h"
#include "json_pick.h"
#include "../../text_cases.h"

#define ROW_UI            1 /* one pixel: the host list and notice answer correctly */
#define ROW_PRESSES       0 /* one pixel per button press */
#define ROW_TIMER         2 /* timer id + 1 pixels once a timer fired */
#define ROW_NOT_DRAWING   4 /* one pixel: drawing outside app_on_draw is refused */
#define ROW_BAD_ARGUMENTS 6 /* pixel 0: wild pointer refused; pixel 2: unknown font refused */
#define ROW_MEASURES 8 /* pixels 0 2 4 6 8: text width, font height, uptime, wall time, three font sizes */
#define ROW_MORE_REFUSALS 10 /* pixels 0..10: see refusals[] in app_on_draw */
#define ROW_BITMAP        12
#define ROW_LINE          14
#define ROW_STORE         16 /* pixels 0..12: see app_on_draw; pixel 20: value from an earlier instance */
#define ROW_DATA 18 /* pixel 0: response arrived whole and in order; pixel 2: failed response distinguished */
#define ROW_TEXT 20
#define ROW_COLOR 60 /* pixels 0 1 4..7: bar with a paper-coloured hole; pixel 10: wrong colour refused */
#define ROW_VALUES                                                                                           \
    63 /* pixel 0: picked values correct; 2: failed request distinguished; 4: no values outside the handler; 6: numbers parse */
#define ROW_PICTURE                                                                                          \
    44 /* picture read from a file with an icon under it; pixel 30: a missing picture is refused */
#define ROW_SCENE_STATE 61
#define ROW_LOCAL_TIME 62 /* pixel 0: no time yet; pixel 2: time broken down; pixel 4: wild pointer refused */

#define BUTTON_DRAW_OUTSIDE  3
#define BUTTON_TRAP          4
/* Not on the device: test_app.c presses these three. */
#define BUTTON_EXIT          7
#define BUTTON_SPIN_FOREVER  8
#define BUTTON_RECURSE       9
#define BUTTON_REDRAW_SOON   10
#define BUTTON_REDRAW_CLEAN  11
#define BUTTON_REDRAW_STREAM 12
#define BUTTON_KEEP_SCENE    13
#define BUTTON_CHECK_SCENE   14
#define BUTTON_CLEAR_SCENE   15
#define BUTTON_INVERT        100
#define BUTTON_NORMAL        101
#define TIMER_ON_FOCUS       1
#define UNKNOWN_FONT         7
#define FAKE_UPTIME_MS       1234 /* value of the test_app.c clocks */
#define FAKE_BOOT_ID         0xB007B007u
#define FAKE_ZONE_OFFSET     3600
#define OFF_THE_SURFACE      300
#define HUGE                 2000000000

/* One past the last byte of this module memory: the bound for every pointer check.
 * Applications are linked with one-byte pages, so `memory.size` counts bytes. */
static size_t memory_end(void)
{
    return (size_t)__builtin_wasm_memory_size(0);
}

static int32_t presses;
static bool    geometry_at_load, header_during_draw;
static int32_t manifest_height;
static int32_t fired_timer = -1;
static int32_t result_outside_draw;
static int32_t found_on_start;
static bool    keep_scene, reads_empty, reads_scene, refuses_scene_write, clears_scene;
static uint8_t scene_data[HOST_SESSION_MAX + 1];

/* What app_on_data saw of request 1: lengths and bytes add up. */
static int32_t data_bytes, data_sum, data_pieces, data_status;
static int32_t data_began, data_ended, data_failed;

static void mark(int32_t x, int32_t row)
{
    gfx_draw_rect(x, row, 1, 1, HOST_RECT_FILLED);
}

/* Never true, but opaque to the compiler: keeps the recursion below from being provably
 * endless, which the compiler would refuse to build. */
static volatile int32_t reached_the_bottom;

/* The result is multiplied and then added to after the call returns, so the compiler
 * cannot turn the recursion into a loop. */
static int32_t descend_forever(int32_t depth)
{
    if (reached_the_bottom) {
        return depth;
    }
    return descend_forever(depth + 1) * depth + 1;
}

/* One pixel of ROW_STORE per correct store answer. */
static void draw_store_checks(void)
{
    static const uint8_t written[] = { 1, 2, 3, 4, 5 };
    uint8_t              read_back[8] = { 0 };
    uint8_t              too_small[2];
    static uint8_t       too_large[HOST_KV_VALUE_MAX + 1];

    if (found_on_start) {
        mark(20, ROW_STORE);
    }
    kv_set("fresh", 5, written, 0);
    const int32_t answers[] = {
        kv_get("fresh", 5, read_back, sizeof read_back) == HOST_ERR_NOT_FOUND,
        kv_set("fresh", 5, written, sizeof written) == HOST_OK &&
            kv_get("fresh", 5, read_back, sizeof read_back) == (int32_t)sizeof written && read_back[0] == 1 &&
            read_back[4] == 5,
        kv_get("fresh", 5, too_small, sizeof too_small) == HOST_ERR_NO_SPACE,
        kv_set("fresh", 5, written, 0) == HOST_OK &&
            kv_get("fresh", 5, read_back, sizeof read_back) == HOST_ERR_NOT_FOUND,
        kv_set("", 0, written, 1) == HOST_ERR_ARGUMENT,
        kv_set("with a gap", 10, written, 1) == HOST_ERR_ARGUMENT,
        kv_set("large", 5, too_large, sizeof too_large) == HOST_ERR_ARGUMENT,
    };
    for (int32_t i = 0; i < (int32_t)(sizeof answers / sizeof answers[0]); i++) {
        if (answers[i]) {
            mark(2 * i, ROW_STORE);
        }
    }
    static const uint8_t for_the_next_life[] = { 7 };
    kv_set("kept", 4, for_the_next_life, sizeof for_the_next_life);
}

static uint8_t small_document[24];
static int     document_registration;
void           app_on_document(int32_t request, int32_t format, int32_t status, int32_t length)
{
    (void)request;
    (void)format;
    (void)status;
    (void)length;
}
void app_on_settings(void)
{
    document_registration = document_buffer_set(small_document, sizeof small_document) == HOST_OK ? 1 : -1;
}
void app_on_load(void)
{
    host_list_t list = { .count = 100, .selected = 99 };
    host_cell_t cell = { .width = 400, .height = 300, .value = "7" };
    manifest_height = gfx_height();
    geometry_at_load = gfx_width() == 400 && (manifest_height == 260 || manifest_height == 300) &&
                       ui_list_visible(&list) > 0 && ui_list_first(&list) > 0 &&
                       ui_cell_fit(&cell, 0, HOST_ICON_NONE) == 1;
    document_buffer_set(small_document, sizeof small_document);
    uint8_t kept;
    found_on_start = kv_get("kept", 4, &kept, sizeof kept) == 1 && kept == 7;
    reads_empty = session_get(scene_data, 0) == 0;
    log_write(HOST_LOG_INFO, "init", 4);
}

/* Notification regressions: installation returns, update traps. */
void app_on_installed(void)
{
    log_write(HOST_LOG_INFO, "installed", 9);
}

void app_on_updated(void)
{
    __builtin_trap();
}

void app_on_focus(void)

{
    timer_set(TIMER_ON_FOCUS, 500);
}

void app_on_blur(void)
{
    if (keep_scene) {
        scene_data[HOST_SESSION_MAX - 1] = 37;
        session_set(scene_data, HOST_SESSION_MAX);
    }
    log_write(HOST_LOG_INFO, "blur", 4);
}

void app_on_button(int32_t event)
{
    int32_t button = BTN_OF(event);
    if (event != button * 16 + BTN_ACTION_OF(event)) {
        __builtin_trap();
    }
    if (button == BUTTON_KEEP_SCENE) {
        keep_scene = true;
        return;
    }
    if (button == BUTTON_CHECK_SCENE) {
        uint8_t small = 5;
        reads_scene = session_get(&small, sizeof small) == HOST_ERR_NO_SPACE && small == 5 &&
                      session_get(scene_data, sizeof scene_data) == HOST_SESSION_MAX &&
                      scene_data[HOST_SESSION_MAX - 1] == 37;
        refuses_scene_write = session_set(scene_data, sizeof scene_data) == HOST_ERR_ARGUMENT &&
                              session_get((void *)0xffffff00u, 1) == HOST_ERR_ARGUMENT;
        return;
    }
    if (button == BUTTON_CLEAR_SCENE) {
        clears_scene = session_set(scene_data, 0) == HOST_OK && session_get(scene_data, 0) == 0;
        return;
    }
    if (button == 102) {
        header_during_draw = true;
        screen_redraw(HOST_REDRAW_NORMAL);
        return;
    }
    if (button == BUTTON_INVERT || button == BUTTON_NORMAL) {
        if (screen_set_inverted(button == BUTTON_INVERT ? -1 : 0) != HOST_OK) {
            __builtin_trap();
        }
        return;
    }
    if (button == BUTTON_TRAP) {
        __builtin_trap();
    }
    if (button == BUTTON_EXIT) {
        screen_leave();
        return;
    }
    if (button == BUTTON_SPIN_FOREVER) {
        for (volatile int32_t turns = 0;; turns++) {
        }
    }
    if (button == BUTTON_RECURSE) {
        presses = descend_forever(1);
    }
    if (button == BUTTON_REDRAW_SOON || button == BUTTON_REDRAW_CLEAN) {
        screen_redraw(button == BUTTON_REDRAW_SOON ? HOST_REDRAW_SOON : HOST_REDRAW_CLEAN);
        return;
    }
    if (button == BUTTON_REDRAW_STREAM) {
        screen_redraw(HOST_REDRAW_NO_BLINK);
        return;
    }
    if (button == BUTTON_DRAW_OUTSIDE) {
        result_outside_draw = gfx_draw_rect(0, 0, 1, 1, HOST_RECT_FILLED);
        return;
    }
    presses += button;
    screen_redraw(HOST_REDRAW_NORMAL);
}

enum { REQUEST_WITH_HEADERS = 3, REQUEST_OF_JSON = 4 };

static bool same_bytes(const char *left, const char *right)
{
    while (*left != '\0' && *left == *right) {
        left++;
        right++;
    }
    return *left == *right;
}

void app_on_data(int32_t request, const uint8_t *data, int32_t length, int32_t flags, int32_t http_status)
{
    if (flags & HOST_DATA_FAILED) {
        data_failed = request;
        return;
    }
    if (request == 40) {
        screen_set_inverted(0);
        return;
    }
    if (request == 30) {
        char cookie[16] = { 0 }, realm[16] = { 0 }, second[16] = { 0 };
        char guard[5] = "keep";
        if (answer_header("SeT-cOoKiE", 10, 0, cookie, sizeof cookie) == 7 && same_bytes(cookie, "sid=one") &&
            answer_header("set-cookie", 10, 1, second, sizeof second) == 7 && same_bytes(second, "sid=two") &&
            answer_header("X-NDM-Realm", 11, 0, realm, sizeof realm) == 6 && same_bytes(realm, "router") &&
            answer_header("set-cookie", 10, 2, second, sizeof second) == HOST_ERR_NOT_FOUND &&
            answer_header("empty", 5, 0, second, 0) == 0 &&
            answer_header("empty", 5, 0, (char *)memory_end(), 0) == 0 &&
            answer_header("set-cookie", 10, 0, guard, sizeof guard) == HOST_ERR_NO_SPACE && guard[0] == 'k' &&
            guard[3] == 'p' &&
            answer_header("set-cookie", 10, -1, second, sizeof second) == HOST_ERR_ARGUMENT &&
            answer_header("set-cookie", 10, 0, second, -1) == HOST_ERR_ARGUMENT &&
            answer_header("set-cookie", -1, 0, second, sizeof second) == HOST_ERR_ARGUMENT &&
            answer_header("bad name", 8, 0, second, sizeof second) == HOST_ERR_ARGUMENT &&
            answer_header((char *)(memory_end() - 2), 10, 0, second, sizeof second) == HOST_ERR_ARGUMENT &&
            answer_header("set-cookie", 10, 0, (char *)(memory_end() - 2), 7) == HOST_ERR_ARGUMENT) {
            screen_request();
        }
        return;
    }
    if (request == 34) {
        char               cookie[32] = "unchanged";
        host_answer_info_t info;
        if (answer_header("set-cookie", 10, 0, cookie, sizeof cookie) == HOST_ERR_NO_SPACE &&
            answer_header("not-present", 11, 0, cookie, sizeof cookie) == HOST_ERR_NO_SPACE &&
            same_bytes(cookie, "unchanged") && answer_info(&info, sizeof info) == sizeof info &&
            same_bytes(info.etag, "kept")) {
            screen_request();
        }
        return;
    }
    if (request == 33) {
        char cookie[32];
        if (answer_header("set-cookie", 10, 0, cookie, sizeof cookie) == HOST_ERR_NOT_FOUND) {
            screen_request();
        }
        return;
    }
    if (request == 31) {
        /* A background response can keep authentication through instance unloading. */
        char cookie[32];
        int  length = answer_header("set-cookie", 10, 0, cookie, sizeof cookie);
        if (length == 7) {
            kv_set("auth_cookie", 11, cookie, length);
        }
        return;
    }
    if (request == 32) {
        char cookie[32];
        if (answer_header("set-cookie", 10, 0, cookie, sizeof cookie) == HOST_ERR_NOT_FOUND &&
            kv_get("auth_cookie", 11, cookie, sizeof cookie) == 7) {
            kv_set("auth_checked", 12, cookie, 7);
        }
        return;
    }
    if (request == REQUEST_WITH_HEADERS) {
        /* asks for the screen when the answer is described as the test sent it */
        struct {
            host_answer_info_t response;
            int32_t            guard;
        } output = { .guard = 12345 };
        host_answer_info_t prefix = { .length = 12345 };
        int32_t            prefix_bytes = answer_info(&prefix, sizeof prefix.status);
        unsigned char      saved_prefix[sizeof prefix];
        for (unsigned i = 0; i < sizeof prefix; i++) {
            saved_prefix[i] = ((unsigned char *)&prefix)[i];
        }
        int32_t zero_bytes = answer_info(&prefix, 0);
        bool    prefix_unchanged = true;
        for (unsigned i = 0; i < sizeof prefix; i++) {
            prefix_unchanged = prefix_unchanged && ((unsigned char *)&prefix)[i] == saved_prefix[i];
        }
        if (answer_info(&output.response, sizeof output) == sizeof output.response && output.guard == 12345 &&
            prefix_bytes == sizeof prefix.status && prefix.status == 304 && prefix.length == 12345 &&
            zero_bytes == 0 && prefix_unchanged && answer_info(&prefix, -1) == HOST_ERR_ARGUMENT &&
            answer_info((host_answer_info_t *)(memory_end() - 2), 4) == HOST_ERR_ARGUMENT &&
            output.response.status == 304 && output.response.length == -1 &&
            output.response.retry_after == 30 && same_bytes(output.response.etag, "\"v7\"") &&
            output.response.link[0] == '\0') {
            screen_request();
        }
        return;
    }
    if (request == REQUEST_OF_JSON) {
        /* an answer in pieces, picked apart by the library */
        static const char *const PATHS[] = { "items[1].name", "count" };
        static json_pick_t       pick;
        if (flags & HOST_DATA_FIRST) {
            json_pick_init(&pick, PATHS, 2);
        }
        json_pick_feed(&pick, (const char *)data, (size_t)length);
        if (flags & HOST_DATA_LAST) {
            json_pick_finish(&pick);
            const char *name = json_pick_value(&pick, 0);
            const char *count = json_pick_value(&pick, 1);
            if (name != NULL && count != NULL && same_bytes(name, "second") && same_bytes(count, "2")) {
                screen_request();
            }
        }
        return;
    }
    if (request != 1) {
        return;
    }
    if (flags & HOST_DATA_FIRST) {
        data_began++;
        data_status = http_status;
    }
    for (int32_t i = 0; i < length; i++) {
        data_sum += data[i];
    }
    data_bytes += length;
    data_pieces++;
    if (flags & HOST_DATA_LAST) {
        data_ended++;
        screen_request();
    }
}

static int32_t values_read_right, values_failed;

static bool same_text(const char *left, const char *right)
{
    while (*left != '\0' && *left == *right) {
        left++;
        right++;
    }
    return *left == *right;
}

void app_on_picked(int32_t request, int32_t http_status)
{
    if (request == 0 && http_status == HOST_FAILED_NO_MEMORY) {
        host_answer_info_t info = { 0 };
        int32_t failure[] = { answer_info(&info, sizeof info), info.status, answer_item(), answer_count(0) };
        kv_set("poll_failed", 11, failure, sizeof failure);
    }
    if (request == 30) {
        app_on_data(request, NULL, 0, HOST_DATA_FIRST | HOST_DATA_LAST, http_status);
        return;
    }
    if (http_status == 0) {
        values_failed = request;
        return;
    }
    int32_t tenths = 0, missing = 0;
    char    text[8], too_small[2];
    values_read_right = request == 3 && http_status == 200 && app_value_number(0, 1, &tenths) &&
                        tenths == -35 && app_value_text(1, text, sizeof text) && same_text(text, "Rain") &&
                        !app_value_number(2, 0, &missing) &&
                        answer_value(2, text, sizeof text) == HOST_ERR_NOT_FOUND &&
                        answer_value(1, too_small, sizeof too_small) == HOST_ERR_NO_SPACE &&
                        answer_value(1, (char *)0xFFFFFF00u, 4) == HOST_ERR_ARGUMENT &&
                        answer_value(99, text, sizeof text) == HOST_ERR_NOT_FOUND &&
                        /* a list path yields its elements and no single value */
                        app_value_count(3) == 2 && app_value_element_text(3, 1, text, sizeof text) &&
                        same_text(text, "b") && answer_value(3, text, sizeof text) == HOST_ERR_NOT_FOUND &&
                        app_value_count(0) == 1 && app_value_count(2) == 0 && answer_item() == -1;
    screen_redraw(HOST_REDRAW_NORMAL);
}

/* Called through a function table, as a C function pointer is. */
static int32_t add_one(int32_t number)
{
    return number + 1;
}
static int32_t add_two(int32_t number)
{
    return number + 2;
}

static bool calls_through_pointers(void)
{
    static int32_t (*volatile const steps[])(int32_t) = { add_one, add_two };
    int32_t number = 0;
    for (int32_t i = 0; i < 2; i++) {
        number = steps[i](number);
    }
    return number == 3;
}

static int32_t alarms_rung;

void app_on_alarm(int32_t id)
{
    alarms_rung += id == 2 ? 1 : 100;
}

/* The arena of sdk/lib/app_alloc.h: pieces do not overlap, any address is allowed, the
 * arena is released back to a mark, and no more than the declared size is handed out. */
static bool memory_is_allocated(void)
{
    int32_t  left_at_first = app_alloc_left();
    int32_t  before = app_alloc_mark();
    uint8_t *first = app_alloc(100);
    int64_t *second = app_alloc(sizeof(int64_t));
    if (first == NULL || second == NULL || left_at_first != 4096 || before != 0 ||
        (size_t)left_at_first >= memory_end()) {
        return false;
    }
    for (int32_t i = 0; i < 100; i++) {
        first[i] = (uint8_t)i;
    }
    *second = -1;
    bool is_apart = (uint8_t *)second >= first + 100 && first[99] == 99;
    bool is_aligned = ((uintptr_t)first & 7) == 0 && ((uintptr_t)second & 7) == 0;
    bool is_counted = app_alloc_left() == left_at_first - 104 - 8;
    bool refuses_too_much = app_alloc(left_at_first) == NULL && app_alloc(0) == NULL && app_alloc(-1) == NULL;
    void *all_the_rest = app_alloc(app_alloc_left());
    bool  takes_the_last = all_the_rest != NULL && app_alloc_left() == 0 && app_alloc(1) == NULL;
    app_alloc_release(before);
    bool is_restored = app_alloc_left() == left_at_first && app_alloc(100) == first;
    app_alloc_release(before);
    return is_apart && is_aligned && is_counted && refuses_too_much && takes_the_last && is_restored;
}

static bool numbers_parse(void)
{
    int32_t number = 0;
    return app_parse_number("12", 0, &number) && number == 12 && app_parse_number("-3.46", 1, &number) &&
           number == -35 && app_parse_number("-3.44", 1, &number) && number == -34 &&
           app_parse_number("0.05", 1, &number) && number == 1 && app_parse_number("7", 2, &number) &&
           number == 700 && app_parse_number("7.5", 0, &number) && number == 8 &&
           app_parse_number("2.999", 2, &number) && number == 300 && !app_parse_number("", 0, &number) &&
           !app_parse_number("-", 0, &number) && !app_parse_number("true", 0, &number) &&
           app_parse_number("1e5", 0, &number) && number == 100000 &&
           app_parse_number("1.25e-02", 3, &number) && number == 13 &&
           !app_parse_number("12345678901", 0, &number) && !app_parse_number("1.2x", 1, &number);
}

void app_on_timer(int32_t id)
{
    fired_timer = id;
    screen_redraw(HOST_REDRAW_NORMAL);
}

void app_on_draw(void)
{
    if (text_contract_cases()) {
        mark(14, ROW_SCENE_STATE);
    }

    if (geometry_at_load) {
        mark(25, 5);
        mark(manifest_height == 300 ? 27 : 29, 5);
    }
    host_chart_t validation_chart = {
        .width = 1, .height = 1, .count = 1, .flags = HOST_CHART_FIXED_RANGE, .minimum = 0, .maximum = 10
    };
    const int32_t chart_value = 1;
    bool          valid_chart = ui_draw_chart(&validation_chart, &chart_value) == HOST_OK;
    validation_chart.maximum = 0;
    bool invalid_chart = ui_draw_chart(&validation_chart, &chart_value) == HOST_ERR_ARGUMENT;
    validation_chart.maximum = 10;
    validation_chart.flags |= 64;
    if (valid_chart && invalid_chart && ui_draw_chart(&validation_chart, &chart_value) == HOST_ERR_ARGUMENT) {
        mark(31, 5);
    }

    if (document_registration == 1) {
        mark(10, ROW_SCENE_STATE);
    }
    if (document_registration == -1) {
        mark(12, ROW_SCENE_STATE);
    }
    static const char             xml[] = "<r><item a='ok'/></r>";
    char                          value[3] = { 0 };
    static const host_xml_field_t fields[] = { { "a", 0, 3, HOST_XML_REQUIRED, { 0 } } };
    if (xml_attrs(xml, sizeof xml - 1, 1, fields, 1, value, sizeof value) == 1 && value[0] == 'o' &&
        value[1] == 'k' &&
        xml_attrs(xml, sizeof xml - 1, 1, (const host_xml_field_t *)0xfffffff0u, 1, value, sizeof value) ==
            HOST_ERR_ARGUMENT &&
        xml_child(xml, sizeof xml - 1, 0, "item", 4, 0) == 1 &&
        xml_child(xml, sizeof xml - 1, 0, (const char *)0xffffffffu, 0, 0) == HOST_ERR_ARGUMENT &&
        xml_child(xml, sizeof xml - 1, 0, (const char *)0, 0, 0) == 1 &&
        xml_attr(xml, sizeof xml - 1, 1, "a", 1, 0, value, sizeof value) == 2 && value[0] == 'o' &&
        value[1] == 'k' && value[2] == 0 &&
        xml_child((const char *)0xfffffff0u, 32, -1, 0, 0, 0) == HOST_ERR_ARGUMENT &&
        xml_attr(xml, sizeof xml - 1, 1, "a", 1, 0, (char *)0xfffffff0u, 32) == HOST_ERR_ARGUMENT) {
        mark(8, ROW_SCENE_STATE);
    }
    char header_text[64] = "OK";
    char status_text[32] = "Ready";
    char excessive_header[HOST_HEADER_TEXT_MAX + 1];
    char excessive_status[HOST_STATUS_TEXT_MAX + 1];
    for (unsigned index = 0; index < sizeof excessive_header; index++) {
        excessive_header[index] = 'x';
    }
    for (unsigned index = 0; index < sizeof excessive_status; index++) {
        excessive_status[index] = 'x';
    }
    if (header_set_text(HOST_HEADER_LEFT, header_text, sizeof header_text) == HOST_OK &&
        header_set_status(HOST_HEADER_RIGHT, HOST_ICON_NONE, status_text, sizeof status_text) == HOST_OK &&
        header_set_text(HOST_HEADER_LEFT, excessive_header, sizeof excessive_header) == HOST_ERR_ARGUMENT &&
        header_set_status(HOST_HEADER_RIGHT, HOST_ICON_NONE, excessive_status, sizeof excessive_status) ==
            HOST_ERR_ARGUMENT &&
        header_set_text(HOST_HEADER_LEFT, (const char *)memory_end(), 64) == HOST_ERR_ARGUMENT &&
        header_set_status(HOST_HEADER_RIGHT, HOST_ICON_NONE, (const char *)memory_end(), 32) ==
            HOST_ERR_ARGUMENT) {
        mark(34, ROW_SCENE_STATE);
    }
    header_set_text(HOST_HEADER_LEFT, "", 0);
    header_set_status(HOST_HEADER_RIGHT, HOST_ICON_NONE, "", 0);
    if (header_during_draw) {
        header_set_text(HOST_HEADER_LEFT, "Draw header", 11);
        header_set_text(HOST_HEADER_RIGHT, "Draw right", 10);
    }
    if (reads_empty) {
        mark(0, ROW_SCENE_STATE);
    }
    if (reads_scene) {
        mark(2, ROW_SCENE_STATE);
    }
    if (refuses_scene_write) {
        mark(4, ROW_SCENE_STATE);
    }
    if (clears_scene) {
        mark(6, ROW_SCENE_STATE);
    }
    gfx_draw_rect(0, ROW_PRESSES, presses, 1, HOST_RECT_FILLED);
    if (fired_timer >= 0) {
        gfx_draw_rect(0, ROW_TIMER, fired_timer + 1, 1, HOST_RECT_FILLED);
    }
    if (result_outside_draw == HOST_ERR_NOT_DRAWING) {
        mark(0, ROW_NOT_DRAWING);
    }

    /* the list keeps the chosen row in sight; a non-list scene or one not owned by the
     * application is refused */
    static const host_list_t at_its_start = { .count = 100, .selected = 0 };
    static const host_list_t at_its_end = { .count = 100, .selected = 99 };
    static const host_list_t off_surface = { .count = 100, .selected = 99, .top = OFF_THE_SURFACE };
    static const host_list_t not_a_list = { .count = -1 };
    static const host_list_t three = { .count = 3 };
    int32_t                  visible = ui_list_visible(&at_its_start);
    if (visible > 0 && ui_list_first(&at_its_start) == 0 && ui_list_first(&at_its_end) == 100 - visible &&
        ui_draw_list_row(&not_a_list, 0, "a", 1, "", 0, HOST_ICON_NONE) == HOST_ERR_ARGUMENT &&
        ui_draw_list_row(&three, 0, "a", 1, "", 0, 999) == HOST_ERR_ARGUMENT &&
        ui_list_visible((const host_list_t *)0xFFFFFF00u) == HOST_ERR_ARGUMENT &&
        ui_draw_list_row(&off_surface, INT32_MIN, "a", 1, "", 0, HOST_ICON_NONE) == HOST_OK &&
        ui_draw_list_row(&off_surface, INT32_MAX, "a", 1, "", 0, HOST_ICON_NONE) == HOST_OK &&
        ui_draw_notice((const host_notice_t *)0xFFFFFF00u) == HOST_ERR_ARGUMENT) {
        mark(0, ROW_UI);
    }

    const char *far_outside_memory = (const char *)0xFFFFFF00u;
    if (gfx_draw_text(0, ROW_TEXT, HOST_FONT_TEXT, far_outside_memory, 16) == HOST_ERR_ARGUMENT) {
        mark(0, ROW_BAD_ARGUMENTS);
    }
    if (gfx_draw_text(0, ROW_TEXT, UNKNOWN_FONT, "x", 1) == HOST_ERR_ARGUMENT) {
        mark(2, ROW_BAD_ARGUMENTS);
    }

    int32_t one_glyph = gfx_text_width(HOST_FONT_TEXT, "I", 1);
    if (one_glyph > 0 && gfx_text_width(HOST_FONT_TEXT, "II", 2) == 2 * one_glyph) {
        mark(0, ROW_MEASURES);
    }
    if (gfx_font_height(HOST_FONT_TEXT) > 0 && gfx_font_height(UNKNOWN_FONT) == HOST_ERR_ARGUMENT) {
        mark(2, ROW_MEASURES);
    }
    if (time_uptime_ms() == FAKE_UPTIME_MS && time_boot_id() == FAKE_BOOT_ID) {
        mark(4, ROW_MEASURES);
    }
    if (time_now() == 0 && time_zone_offset() == FAKE_ZONE_OFFSET) {
        mark(6, ROW_MEASURES);
    }
    if (gfx_font_height(HOST_FONT_HUGE) > gfx_font_height(HOST_FONT_DISPLAY) &&
        gfx_font_height(HOST_FONT_DISPLAY) > gfx_font_height(HOST_FONT_LARGE) &&
        gfx_font_height(HOST_FONT_LARGE) > gfx_font_height(HOST_FONT_MEDIUM) &&
        gfx_font_height(HOST_FONT_MEDIUM) > gfx_font_height(HOST_FONT_TEXT) &&
        gfx_font_height(HOST_FONT_TEXT) > gfx_font_ascent(HOST_FONT_TEXT) &&
        gfx_font_ascent(HOST_FONT_TEXT) > gfx_font_cap_height(HOST_FONT_TEXT) &&
        gfx_font_cap_height(HOST_FONT_TEXT) > 0 && gfx_font_ascent(UNKNOWN_FONT) == HOST_ERR_ARGUMENT &&
        gfx_font_cap_height(UNKNOWN_FONT) == HOST_ERR_ARGUMENT) {
        mark(8, ROW_MEASURES);
    }

    /* Longer than the host takes at once: cut, not refused. */
    static char long_text[400];
    for (int32_t i = 0; i < (int32_t)sizeof long_text; i++) {
        long_text[i] = 'I';
    }
    const uint8_t *bits_outside_memory = (const uint8_t *)far_outside_memory;
    const int32_t  refusals[] = {
        timer_set(HOST_TIMER_COUNT, 10),
        timer_set(0, -1),
        gfx_draw_bitmap(0, 0, 8, 8, bits_outside_memory),
        gfx_draw_text(0, 0, HOST_FONT_TEXT, "x", -1),
        gfx_draw_rect(0, 0, HUGE, HUGE, HOST_RECT_FILLED),
        gfx_draw_line(0, 0, HUGE, HUGE),
    };
    for (int32_t i = 0; i < (int32_t)(sizeof refusals / sizeof refusals[0]); i++) {
        if (refusals[i] == HOST_ERR_ARGUMENT) {
            mark(2 * i, ROW_MORE_REFUSALS);
        }
    }
    if (gfx_draw_text(0, OFF_THE_SURFACE, HOST_FONT_TEXT, long_text, sizeof long_text) ==
        HOST_TEXT_MAX * one_glyph) {
        mark(12, ROW_MORE_REFUSALS);
    }

    draw_store_checks();

    /* test_app.c sends 2500 bytes of value 3 in three pieces with status 200 */
    if (data_began == 1 && data_ended == 1 && data_pieces == 3 && data_bytes == 2500 && data_sum == 7500 &&
        data_status == 200) {
        mark(0, ROW_DATA);
    }
    if (data_failed == 2) {
        mark(2, ROW_DATA);
    }

    static const uint8_t ink_at_0_and_2[] = { 0xA0 };
    gfx_draw_bitmap(0, ROW_BITMAP, 3, 1, ink_at_0_and_2);
    gfx_draw_line(0, ROW_LINE, 3, ROW_LINE);
    gfx_draw_text(0, ROW_TEXT, HOST_FONT_TEXT, "I", 1);

    gfx_draw_rect(0, ROW_COLOR, 8, 1, HOST_RECT_FILLED);
    if (gfx_set_color(HOST_PAPER) == HOST_OK) {
        gfx_draw_rect(2, ROW_COLOR, 2, 1, HOST_RECT_FILLED);
        /* a clear bitmap bit leaves the bar alone, a set bit is paper */
        static const uint8_t nothing_set[] = { 0x00 };
        gfx_draw_bitmap(4, ROW_COLOR, 4, 1, nothing_set);
    }
    /* half dark: every other pixel of the row, by the host pattern */
    if (gfx_set_color(8) == HOST_OK) {
        gfx_draw_rect(16, ROW_COLOR, 16, 1, HOST_RECT_FILLED);
    }
    if (gfx_set_color(HOST_INK + 1) == HOST_ERR_ARGUMENT && gfx_set_color(-1) == HOST_ERR_ARGUMENT &&
        gfx_set_color(HOST_INK) == HOST_OK) {
        mark(10, ROW_COLOR);
    }

    if (values_read_right) {
        mark(0, ROW_VALUES);
    }
    if (values_failed == 5) {
        mark(2, ROW_VALUES);
    }
    char no_value[4];
    if (answer_value(0, no_value, sizeof no_value) == HOST_ERR_NOT_FOUND) {
        mark(4, ROW_VALUES);
    }
    if (numbers_parse()) {
        mark(6, ROW_VALUES);
    }
    if (memory_is_allocated()) {
        mark(20, ROW_VALUES);
    }
    if (calls_through_pointers()) {
        mark(8, ROW_VALUES);
    }
    if (poll_run(1) == HOST_OK && poll_run(2) == HOST_ERR_ARGUMENT && poll_run(-1) == HOST_ERR_ARGUMENT) {
        mark(12, ROW_VALUES);
    }
    if (poll_set_interval(0, 0) == HOST_OK && poll_set_interval(0, 3600) == HOST_OK &&
        poll_set_interval(1, 60) == HOST_ERR_ARGUMENT && poll_set_interval(0, 9) == HOST_ERR_ARGUMENT &&
        poll_set_interval(0, 86401) == HOST_ERR_ARGUMENT && poll_set_interval(0, -1) == HOST_ERR_ARGUMENT &&
        poll_set_interval(0, 600) == HOST_ERR_FAILED && alarm_set(2, 120) == HOST_OK &&
        alarm_set(2, -1) == HOST_ERR_ARGUMENT && alarm_set(2, 0) == HOST_OK &&
        alarm_set(HOST_ALARM_COUNT, 5) == HOST_ERR_ARGUMENT && alarm_set(-1, 5) == HOST_ERR_ARGUMENT &&
        alarm_set_at(1, 1800000000) == HOST_OK && alarm_set_at(1, 0) == HOST_ERR_ARGUMENT &&
        file_write("cache.bin", 9, 4, "abc", 3) == HOST_OK &&
        file_write("../x", 4, 0, "abc", 3) == HOST_ERR_ARGUMENT &&
        file_write("cache.bin", 9, -1, "abc", 3) == HOST_ERR_ARGUMENT &&
        file_write("cache.bin", 9, 0, (const void *)0xFFFFFF00u, 3) == HOST_ERR_ARGUMENT) {
        mark(14, ROW_VALUES);
    }
    static const char URL[] = "https://api.example.com/do?x={{token}}";
    static const char HEADERS[] = "Accept: application/json\nX-Token: {{token}}\n";
    static const char BODY[] = "{\"a\":1}";
    static const char FIVE_HEADERS[] = "A: 1\nB: 2\nC: 3\nD: 4\nE: 5";
    enum { REQUEST_ACTION = HOST_REQUEST_LAST };
    if (http_send(REQUEST_ACTION, HOST_HTTP_POST, URL, sizeof URL - 1, HEADERS, sizeof HEADERS - 1, BODY,
                  sizeof BODY - 1) == HOST_OK &&
        /* A tag that could be taken for a poll, and a negative tag. */
        http_send(HOST_REQUEST_FIRST - 1, HOST_HTTP_GET, URL, sizeof URL - 1, "", 0, "", 0) ==
            HOST_ERR_ARGUMENT &&
        http_send(INT32_MIN, HOST_HTTP_GET, URL, sizeof URL - 1, "", 0, "", 0) == HOST_ERR_ARGUMENT &&
        http_send(REQUEST_ACTION, HOST_HTTP_GET, URL, sizeof URL - 1, "", 0, BODY, sizeof BODY - 1) ==
            HOST_ERR_ARGUMENT &&
        http_send(REQUEST_ACTION, HOST_HTTP_HEAD, URL, sizeof URL - 1, "", 0, BODY, sizeof BODY - 1) ==
            HOST_ERR_ARGUMENT &&
        http_send(REQUEST_ACTION, HOST_HTTP_METHOD_LAST + 1, URL, sizeof URL - 1, "", 0, "", 0) ==
            HOST_ERR_ARGUMENT &&
        http_send(REQUEST_ACTION, HOST_HTTP_GET, "http://a/\nHost: b", 17, "", 0, "", 0) ==
            HOST_ERR_ARGUMENT &&
        http_send(REQUEST_ACTION, HOST_HTTP_GET, URL, sizeof URL - 1, "no colon here", 13, "", 0) ==
            HOST_ERR_ARGUMENT &&
        http_send(REQUEST_ACTION, HOST_HTTP_GET, URL, sizeof URL - 1, FIVE_HEADERS, sizeof FIVE_HEADERS - 1,
                  "", 0) == HOST_ERR_ARGUMENT &&
        http_send(REQUEST_ACTION, HOST_HTTP_GET, URL, 0, "", 0, "", 0) == HOST_ERR_ARGUMENT &&
        http_send(REQUEST_ACTION, HOST_HTTP_GET, (const char *)0xFFFFFF00u, 8, "", 0, "", 0) ==
            HOST_ERR_ARGUMENT) {
        mark(18, ROW_VALUES);
    }
    static const char    ADDRESS[] = "tcp://{{node}}";
    static const uint8_t COMMAND[] = { 0x3C, 0x01, 0x00, 0x14 };
    enum { REQUEST_EXCHANGE = HOST_REQUEST_FIRST + 7 };
    if (raw_tcp_send(REQUEST_EXCHANGE, ADDRESS, sizeof ADDRESS - 1, COMMAND, sizeof COMMAND, 300, 2000) ==
            HOST_OK &&
        /* A tag that could be taken for a poll. */
        raw_tcp_send(HOST_REQUEST_FIRST - 1, ADDRESS, sizeof ADDRESS - 1, COMMAND, sizeof COMMAND, 300,
                     2000) == HOST_ERR_ARGUMENT &&
        /* Times outside the limits, and a silence longer than the listening. */
        raw_tcp_send(REQUEST_EXCHANGE, ADDRESS, sizeof ADDRESS - 1, COMMAND, sizeof COMMAND,
                     HOST_TCP_QUIET_MIN_MS - 1, 2000) == HOST_ERR_ARGUMENT &&
        raw_tcp_send(REQUEST_EXCHANGE, ADDRESS, sizeof ADDRESS - 1, COMMAND, sizeof COMMAND, 300,
                     HOST_TCP_LISTEN_MAX_MS + 1) == HOST_ERR_ARGUMENT &&
        raw_tcp_send(REQUEST_EXCHANGE, ADDRESS, sizeof ADDRESS - 1, COMMAND, sizeof COMMAND, 300, 0) ==
            HOST_ERR_ARGUMENT &&
        raw_tcp_send(REQUEST_EXCHANGE, ADDRESS, sizeof ADDRESS - 1, COMMAND, sizeof COMMAND, 2001, 2000) ==
            HOST_ERR_ARGUMENT &&
        raw_tcp_send(REQUEST_EXCHANGE, ADDRESS, sizeof ADDRESS - 1, COMMAND, sizeof COMMAND, -1, 2000) ==
            HOST_ERR_ARGUMENT &&
        /* Too many bytes, bytes and an address outside the memory, no address, a line break. */
        raw_tcp_send(REQUEST_EXCHANGE, ADDRESS, sizeof ADDRESS - 1, COMMAND, HOST_TCP_DATA_MAX + 1, 300,
                     2000) == HOST_ERR_ARGUMENT &&
        raw_tcp_send(REQUEST_EXCHANGE, ADDRESS, sizeof ADDRESS - 1, COMMAND, -1, 300, 2000) ==
            HOST_ERR_ARGUMENT &&
        raw_tcp_send(REQUEST_EXCHANGE, ADDRESS, sizeof ADDRESS - 1, (const void *)0xFFFFFF00u, 4, 300,
                     2000) == HOST_ERR_ARGUMENT &&
        raw_tcp_send(REQUEST_EXCHANGE, (const char *)0xFFFFFF00u, 8, COMMAND, sizeof COMMAND, 300, 2000) ==
            HOST_ERR_ARGUMENT &&
        raw_tcp_send(REQUEST_EXCHANGE, ADDRESS, 0, COMMAND, sizeof COMMAND, 300, 2000) == HOST_ERR_ARGUMENT &&
        raw_tcp_send(REQUEST_EXCHANGE, "tcp://a:1\nb", 11, COMMAND, sizeof COMMAND, 300, 2000) ==
            HOST_ERR_ARGUMENT &&
        /* Nothing to send, and listening without a silence, are exchanges too. */
        raw_tcp_send(REQUEST_EXCHANGE + 1, ADDRESS, sizeof ADDRESS - 1, COMMAND, 0, 0,
                     HOST_TCP_LISTEN_MAX_MS) == HOST_OK) {
        mark(22, ROW_VALUES);
    }
    if (alarms_rung == 1) {
        mark(16, ROW_VALUES);
    }
    char piece[4] = { 0 };
    if (file_size("data.bin", 8) == 10 && file_read("data.bin", 8, 4, piece, 3) == 3 && piece[0] == '4' &&
        piece[2] == '6' && file_read("data.bin", 8, 8, piece, 4) == 2 &&
        file_read("data.bin", 8, 10, piece, 4) == 0 && file_size("none.bin", 8) == HOST_ERR_NOT_FOUND &&
        file_size("../x", 4) == HOST_ERR_ARGUMENT && file_size(".hidden", 7) == HOST_ERR_ARGUMENT &&
        file_size("", 0) == HOST_ERR_ARGUMENT &&
        file_read("data.bin", 8, -1, piece, 4) == HOST_ERR_ARGUMENT &&
        file_read("data.bin", 8, 0, (void *)0xFFFFFF00u, 4) == HOST_ERR_ARGUMENT) {
        mark(10, ROW_VALUES);
    }

    host_local_time_t now;
    int32_t           local_time_result = time_local(&now);
    if (time_now() == 0 && local_time_result == HOST_ERR_NOT_FOUND) {
        mark(0, ROW_LOCAL_TIME);
    }
    /* 2026-11-11 23:30:15 UTC, one hour east: already Thursday the 12th */
    if (local_time_result == HOST_OK && now.year == 2026 && now.month == 11 && now.day == 12 &&
        now.weekday == 4 && now.hour == 0 && now.minute == 30 && now.second == 15) {
        mark(2, ROW_LOCAL_TIME);
    }
    if (time_local((host_local_time_t *)far_outside_memory) == HOST_ERR_ARGUMENT) {
        mark(4, ROW_LOCAL_TIME);
    }
    /* Any moment, not only now: 2026-11-14 22:13:20 UTC, one hour east. */
    host_local_time_t then;
    if (time_local_at(1794694400, &then) == HOST_OK && then.year == 2026 && then.month == 11 &&
        then.day == 14 && then.weekday == 6 && then.hour == 23 && then.minute == 13 && then.second == 20) {
        mark(6, ROW_LOCAL_TIME);
    }
    /* And back, to the second. */
    int64_t moment;
    if (time_from_local(&then, &moment) == HOST_OK && moment == 1794694400) {
        mark(8, ROW_LOCAL_TIME);
    }
    /* After the clocks moved ahead one hour (the test zone does at the start of 2030),
     * two in the morning is midnight UTC. */
    const host_local_time_t summer = { .year = 2030, .month = 1, .day = 1, .hour = 2 };
    if (time_from_local(&summer, &moment) == HOST_OK && moment == 1893456000) {
        mark(10, ROW_LOCAL_TIME);
    }
    /* A day past the end of its month counts into the next. */
    const host_local_time_t day_32 = { .year = 2026, .month = 1, .day = 32 };
    const host_local_time_t february = { .year = 2026, .month = 2, .day = 1 };
    int64_t                 next_month;
    if (time_from_local(&day_32, &moment) == HOST_OK && time_from_local(&february, &next_month) == HOST_OK &&
        moment == next_month) {
        mark(12, ROW_LOCAL_TIME);
    }
    /* Central Europe 2026 spring gap and autumn fold. */
    const host_local_time_t gap = { .year = 2026, .month = 3, .day = 29, .hour = 2, .minute = 30 };
    const host_local_time_t fold = { .year = 2026, .month = 10, .day = 25, .hour = 2, .minute = 30 };
    if (time_from_local(&gap, &moment) == HOST_OK && moment == 1774747800) {
        mark(14, ROW_LOCAL_TIME);
    }
    if (time_from_local(&fold, &moment) == HOST_OK && moment == 1792888200) {
        mark(16, ROW_LOCAL_TIME);
    }
    moment = 12345;
    if (time_from_local((const host_local_time_t *)memory_end(), &moment) == HOST_ERR_ARGUMENT &&
        moment == 12345 && time_from_local(&then, (int64_t *)memory_end()) == HOST_ERR_ARGUMENT) {
        mark(18, ROW_LOCAL_TIME);
    }
    static const int64_t invalid_moments[] = {
        INT64_MIN, INT64_MAX, -1, -299851200, HOST_TIME_MIN - 1, HOST_TIME_MAX + 1,
    };
    bool range_checked = true;
    for (unsigned i = 0; i < sizeof invalid_moments / sizeof invalid_moments[0]; i++) {
        host_local_time_t untouched = { .year = 12345, .second = 54321 };
        char              text[2] = { 'x', 'y' };
        range_checked = range_checked && time_local_at(invalid_moments[i], &untouched) == HOST_ERR_ARGUMENT &&
                        untouched.year == 12345 && untouched.month == 0 && untouched.day == 0 &&
                        untouched.weekday == 0 && untouched.hour == 0 && untouched.minute == 0 &&
                        untouched.second == 54321 &&
                        time_text(invalid_moments[i], HOST_TIME_CLOCK, text, sizeof text) ==
                            HOST_ERR_ARGUMENT &&
                        text[0] == 'x' && text[1] == 'y' &&
                        alarm_set_at(0, invalid_moments[i]) == HOST_ERR_ARGUMENT;
    }
    range_checked = range_checked && alarm_set_at(0, HOST_CLOCK_MIN - 1) == HOST_ERR_ARGUMENT &&
                    alarm_set_at(0, HOST_CLOCK_MAX + 1) == HOST_ERR_ARGUMENT;
    if (range_checked) {
        mark(22, ROW_LOCAL_TIME);
    }
    static const host_local_time_t invalid_fields[] = {
        { .year = INT32_MAX,
          .month = INT32_MIN,
          .day = INT32_MAX,
          .hour = INT32_MAX,
          .minute = INT32_MIN,
          .second = INT32_MAX },
        { .year = INT32_MIN },
        { .year = 1969 },
        { .year = 2101 },
        { .year = 1970, .month = 1, .day = 1 }, /* before the UTC lower bound in this zone */
    };
    bool fields_checked = true;
    for (unsigned i = 0; i < sizeof invalid_fields / sizeof invalid_fields[0]; i++) {
        moment = 12345;
        fields_checked = fields_checked &&
                         time_from_local(&invalid_fields[i], &moment) == HOST_ERR_ARGUMENT && moment == 12345;
    }
    if (fields_checked) {
        mark(24, ROW_LOCAL_TIME);
    }
    bool                 boundaries_checked = true;
    static const int64_t boundaries[] = { 0, 15681600, 946684800, HOST_CLOCK_MIN - 1, HOST_TIME_MAX };
    for (unsigned i = 0; i < sizeof boundaries / sizeof boundaries[0]; i++) {
        host_local_time_t parts;
        boundaries_checked = boundaries_checked && time_local_at(boundaries[i], &parts) == HOST_OK &&
                             time_from_local(&parts, &moment) == HOST_OK && moment == boundaries[i];
    }
    const host_local_time_t carried_year = { .year = 1969, .month = 13, .day = 1, .hour = 1 };
    if (boundaries_checked && time_from_local(&carried_year, &moment) == HOST_OK && moment == HOST_TIME_MIN) {
        mark(26, ROW_LOCAL_TIME);
    }
    char empty_text[2] = { 'x', 'y' };
    bool zero_capacity_checked =
        time_text(HOST_TIME_MIN, HOST_TIME_CLOCK, empty_text, 0) == 0 &&
        time_text(HOST_TIME_MAX, HOST_TIME_WEEKDAY_SHORT, (char *)memory_end(), 0) == 0 &&
        time_text(HOST_TIME_MIN - 1, HOST_TIME_CLOCK, empty_text, 0) == HOST_ERR_ARGUMENT &&
        time_text(HOST_TIME_MAX + 1, HOST_TIME_CLOCK, empty_text, 0) == HOST_ERR_ARGUMENT &&
        time_text(HOST_TIME_MIN, -1, empty_text, 0) == HOST_ERR_ARGUMENT &&
        time_text(HOST_TIME_MIN, HOST_TIME_WEEKDAY_SHORT + 1, empty_text, 0) == HOST_ERR_ARGUMENT &&
        time_text(HOST_TIME_MIN, HOST_TIME_CLOCK, (char *)(memory_end() + 1), 0) == HOST_ERR_ARGUMENT &&
        time_text(HOST_TIME_MIN, HOST_TIME_CLOCK, empty_text, -1) == HOST_ERR_ARGUMENT;
    if (zero_capacity_checked && empty_text[0] == 'x' && empty_text[1] == 'y') {
        mark(32, ROW_LOCAL_TIME);
    }
    char epoch_text[5];
    if (time_text(0, HOST_TIME_CLOCK, epoch_text, sizeof epoch_text) == 5 && epoch_text[0] == '0' &&
        epoch_text[1] == '1' && epoch_text[2] == ':' && epoch_text[3] == '0' && epoch_text[4] == '0') {
        mark(28, ROW_LOCAL_TIME);
    }
    if (time_local_at(0, &then) == HOST_OK && then.year == 1970 && then.month == 1 && then.day == 1 &&
        then.hour == 1 && then.weekday == 4) {
        mark(30, ROW_LOCAL_TIME);
    }
    host_answer_info_t outside;
    if (answer_info(&outside, sizeof outside) == HOST_ERR_NOT_FOUND &&
        answer_header("set-cookie", 10, 0, (char *)&outside, sizeof outside) == HOST_ERR_NOT_FOUND) {
        mark(20, ROW_LOCAL_TIME);
    }

    /* Far beyond the surface: vanishes, does not wrap. */
    gfx_draw_rect(gfx_width(), gfx_height(), 5000, 5000, HOST_RECT_FILLED);

    /* The file is "0123456789": its first two bytes as a row of sixteen. */
    gfx_draw_bitmap_file(0, ROW_PICTURE, 16, 1, "data.bin", 8, 0);
    gfx_draw_icon(0, ROW_PICTURE + 2, HOST_ICON_PLUS, 1);
    if (gfx_draw_bitmap_file(0, ROW_PICTURE, 16, 1, "none.bin", 8, 0) == HOST_ERR_NOT_FOUND &&
        gfx_draw_bitmap_file(0, ROW_PICTURE, 16, 1, "data.bin", 8, 9) == HOST_ERR_NOT_FOUND &&
        gfx_draw_icon(0, 0, 99, 1) == HOST_ERR_ARGUMENT &&
        gfx_draw_icon(0, 0, HOST_ICON_PLUS, 0) == HOST_ERR_ARGUMENT) {
        mark(30, ROW_PICTURE);
    }
}
