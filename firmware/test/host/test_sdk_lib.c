/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * The SDK's library, what every application links: text, settings read from
 * the store, paces, places, dates, centring by ink. The host's calls it makes
 * are stood in for here.
 */
#define HOST_IMPORT(name, ...) __VA_ARGS__
#define APP_EXPORT(name, ...)  __VA_ARGS__
#include "host_api.h"

#include "tinytest.h"

/* ---- the host, stood in for ---- */

#define STORE_MAX 8
static struct {
    char    key[16];
    char    value[256];
    int32_t length;
} store[STORE_MAX];
static int store_count;

static void store_put(const char *key, const char *value)
{
    snprintf(store[store_count].key, sizeof store[0].key, "%s", key);
    snprintf(store[store_count].value, sizeof store[0].value, "%s", value);
    store[store_count].length = (int32_t)strlen(value);
    store_count++;
}

int32_t kv_get(const char *key, int32_t key_length, void *value, int32_t capacity)
{
    for (int i = 0; i < store_count; i++) {
        if ((int32_t)strlen(store[i].key) == key_length &&
            memcmp(store[i].key, key, (size_t)key_length) == 0) {
            if (store[i].length > capacity) {
                return HOST_ERR_ARGUMENT;
            }
            memcpy(value, store[i].value, (size_t)store[i].length);
            return store[i].length;
        }
    }
    return 0;
}

int32_t kv_set(const char *key, int32_t key_length, const void *value, int32_t length)
{
    (void)key;
    (void)key_length;
    (void)value;
    (void)length;
    return HOST_OK;
}

/* The session as the host keeps it: one block, copied in and out whole. */
static uint8_t session[HOST_SESSION_MAX];
static int32_t session_length;

int32_t session_set(const void *data, int32_t length)
{
    if (length < 0 || length > HOST_SESSION_MAX) {
        return HOST_ERR_ARGUMENT;
    }
    memcpy(session, data, (size_t)length);
    session_length = length;
    return HOST_OK;
}

int32_t session_get(void *buffer, int32_t capacity)
{
    if (session_length > capacity) {
        return HOST_ERR_NO_SPACE;
    }
    memcpy(buffer, session, (size_t)session_length);
    return session_length;
}

int32_t time_text(int64_t unix_time, int32_t style, char *text, int32_t capacity)
{
    (void)unix_time;
    (void)style;
    static const char SAID[] = "Fri 13 Nov";
    int32_t           length = (int32_t)sizeof SAID - 1 < capacity ? (int32_t)sizeof SAID - 1 : capacity;
    memcpy(text, SAID, (size_t)length);
    return length;
}

static int32_t fill_result = HOST_OK;
static int32_t fill_calls;
int32_t        text_fill(const char *pattern, int32_t pattern_length, const host_text_argument_t *arguments,
                         int32_t count, char *text, int32_t capacity)
{
    (void)arguments;
    (void)count;
    fill_calls++;
    if (fill_result < 0) {
        return fill_result;
    }
    int32_t length = pattern_length < capacity ? pattern_length : capacity;
    memcpy(text, pattern, (size_t)length);
    return length;
}

/* A typeface whose ink starts two pixels from the left and ends four before the advance's end. */
static int ink_answers = 1;
int32_t    gfx_text_width(int32_t font, const char *text, int32_t length)
{
    (void)font;
    (void)text;
    return 10 * length;
}
int32_t gfx_text_ink(int32_t font, const char *text, int32_t length, host_text_ink_t *ink)
{
    (void)font;
    (void)text;
    if (!ink_answers) {
        return HOST_ERR_ARGUMENT;
    }
    ink->first_x = 2;
    ink->end_x = 10 * length - 4;
    return HOST_OK;
}
int32_t gfx_draw_text(int32_t x, int32_t y, int32_t font, const char *text, int32_t length)
{
    (void)x;
    (void)y;
    (void)font;
    (void)text;
    return 10 * length;
}
int32_t ui_draw_actions(const char *ok, int32_t ok_length, const char *back, int32_t back_length)
{
    (void)ok;
    (void)ok_length;
    (void)back;
    (void)back_length;
    return HOST_OK;
}
/* A cell fits in the size given by its value's length: longer values get larger size numbers,
 * which are smaller type. The drawn sizes are kept for the checks. */
static int32_t drawn_sizes[4], drawn_cells;
int32_t        ui_cell_fit(const host_cell_t *cell, const uint8_t *picture, int32_t icon)
{
    (void)picture;
    (void)icon;
    return 1 + (int32_t)strlen(cell->value) / 4;
}
int32_t ui_draw_cell(const host_cell_t *cell, const uint8_t *picture, int32_t icon)
{
    (void)picture;
    (void)icon;
    if (drawn_cells < 4) {
        drawn_sizes[drawn_cells++] = cell->size;
    }
    return HOST_OK;
}
static char    header_text[HOST_HEADER_TEXT_MAX + 1];
static int32_t header_calls;
int32_t        header_set_text(int32_t side, const char *text, int32_t length)
{
    CHECK(side == HOST_HEADER_LEFT && length >= 0 && length <= HOST_HEADER_TEXT_MAX);
    memcpy(header_text, text, (size_t)length);
    header_text[length] = '\0';
    header_calls++;
    return HOST_OK;
}

/* What app_nav_draw_title() drew, as text at x of a style. */
static char    drawn[4][16];
static int32_t drawn_x[4], drawn_y[4], drawn_style[4], drawn_count;
int32_t ui_draw_text(int32_t x, int32_t y, int32_t style, const char *text, int32_t length, int32_t max_width)
{
    (void)max_width;
    if (drawn_count < 4) {
        int32_t at = 0;
        for (; at < length && at < 15; at++) {
            drawn[drawn_count][at] = text[at];
        }
        drawn[drawn_count][at] = '\0';
        drawn_x[drawn_count] = x;
        drawn_y[drawn_count] = y;
        drawn_style[drawn_count++] = style;
    }
    return 10 * length;
}
int32_t ui_text_width(int32_t style, const char *text, int32_t length)
{
    (void)style;
    (void)text;
    return 10 * length;
}
int32_t ui_text_height(int32_t style)
{
    return style == HOST_UI_CAPTION ? 14 : 24;
}
int32_t gfx_font_ascent(int32_t font)
{
    return font == HOST_FONT_SMALL ? 11 : 19;
}
int32_t gfx_width(void)
{
    return 400;
}
int32_t answer_value(int32_t index, char *text, int32_t capacity)
{
    (void)index;
    (void)text;
    (void)capacity;
    return -1;
}
int32_t answer_count(int32_t index)
{
    (void)index;
    return -1;
}
int32_t answer_element(int32_t index, int32_t element, char *text, int32_t capacity)
{
    (void)index;
    (void)element;
    (void)text;
    (void)capacity;
    return -1;
}

#include "../../../sdk/lib/app_text.c"
#include "../../../sdk/lib/app_fixed.c"
#include "../../../sdk/lib/app_values.c"
#include "../../../sdk/lib/app_state.c"
#include "../../../sdk/lib/app_days.c"
#include "../../../sdk/lib/app_draw.c"
#include "../../../sdk/lib/app_nav.c"

static void test_text(void)
{
    CHECK(app_text_equal("min", "min") && !app_text_equal("min", "mint") && !app_text_equal("", "a"));
    CHECK(app_text_equal("", ""));
    CHECK(app_text_starts("MOEX:SBER", "MOEX:") && app_text_starts("a", "") &&
          !app_text_starts("MO", "MOEX"));

    /* A copy too long is cut between characters, never inside one. */
    char cut[6];
    app_text_copy(cut, sizeof cut, "ab\xD0\x96\xD0\x96");
    CHECK_STR(cut, "ab\xD0\x96");

    char       untouched = 'x';
    app_text_t text;
    for (int32_t size = 0; size >= -1; size--) {
        app_text_start(&text, &untouched, size);
        app_text_add(&text, "more");
        app_text_add(&text, "\x80");
        app_text_add_number(&text, -123);
        app_text_add_padded(&text, 7, 2);
        app_text_copy(&untouched, size, "copy");
        CHECK(untouched == 'x');
        app_text_start(&text, NULL, size);
        app_text_add(&text, "more");
        app_text_add(&text, "\x80");
        app_text_add_number(&text, -123);
        app_text_add_padded(&text, 7, 2);
        app_text_copy(NULL, size, "copy");
        app_text_copy(NULL, size, "\x80");
    }
    char terminator[2] = { 'x', 'y' };
    app_text_copy(terminator, 1, "more");
    CHECK(terminator[0] == '\0' && terminator[1] == 'y');

    char said[32];
    CHECK(app_time_text(0, HOST_TIME_DATE, said, sizeof said) == 10);
    CHECK_STR(said, "Fri 13 Nov");
    char tight[4];
    CHECK(app_time_text(0, HOST_TIME_DATE, tight, sizeof tight) == 3 && tight[3] == '\0');
    CHECK(app_time_text(0, HOST_TIME_DATE, tight, 0) == 0);
}

static void test_cells_in_one_size(void)
{
    host_cell_t cells[3] = { { .value = "1" }, { .value = "12345678" }, { .value = "12" } };
    drawn_cells = 0;
    app_draw_cells(cells, 0, 0, 3);
    CHECK(drawn_cells == 3);
    CHECK(drawn_sizes[0] == 3 && drawn_sizes[1] == 3 && drawn_sizes[2] == 3); /* the longest's size */
}

static void test_session(void)
{
    typedef struct {
        int32_t page, row;
    } place_t;
    APP_SESSION_FITS(place_t);
    place_t here = { 2, 7 }, back = { -1, -1 };
    CHECK(!app_session_load(&back, sizeof back)); /* nothing kept yet */
    CHECK(back.page == -1);
    CHECK(app_session_save(&here, sizeof here));
    CHECK(app_session_load(&back, sizeof back) && back.page == 2 && back.row == 7);
    int32_t other = 9;
    CHECK(!app_session_load(&other, sizeof other)); /* another size is another struct */
    CHECK(other == 9);
}

static void test_fixed_numbers_at_the_edges(void)
{
    int64_t value = 7;
    CHECK(!app_fixed_parse("1234567890123456789", 0, &value)); /* a 19th digit would be lost */
    CHECK(!app_fixed_parse("9223372036854775808", 0, &value));
    CHECK(value == 7);
    CHECK(!app_fixed_parse("9.223372036854775808e18", 0, &value));
    CHECK(!app_fixed_parse("-9.223372036854775808e18", 0, &value));
    CHECK(!app_fixed_parse("1.234567890123456789e16", 2, &value));
    CHECK(!app_fixed_parse("123456789012345678.6", 0, &value));
    CHECK(value == 7);
    CHECK(app_fixed_parse("9.223372036854775800e18", 0, &value) && value == 9223372036854775800LL);
    CHECK(app_fixed_parse("123456789012345678.4", 0, &value) && value == 123456789012345678LL);
    CHECK(app_fixed_parse("1.234567890123456789", 2, &value) && value == 123);
    CHECK(app_fixed_parse("1.235000000000000009", 2, &value) && value == 124);
    CHECK(app_fixed_parse("123456789012345678", 0, &value) && value == 123456789012345678LL);
    CHECK(app_fixed_ratio(4000000000000000000LL, 8000000000000000000LL, 1) == 5);
    CHECK(app_fixed_ratio(1, 3, 2) == 33);
    CHECK(app_fixed_ratio(7600000000000000000LL, 8000000000000000001LL, 1) == 9);
    CHECK(app_fixed_ratio(-7600000000000000000LL, 8000000000000000001LL, 1) == -9);
    CHECK(app_fixed_ratio(7600000000000000000LL, 8000000000000000000LL, 1) == 10);
    CHECK(app_fixed_ratio(7600000000000000001LL, -8000000000000000000LL, 1) == -10);
    CHECK(app_fixed_ratio(INT64_MIN, INT64_MIN, 2) == 100);
    CHECK(app_fixed_ratio(INT64_MAX - 1, INT64_MAX, 9) == 1000000000);
    CHECK(app_fixed_ratio(INT64_MIN, 1, 0) == INT64_MIN);
    CHECK(app_fixed_ratio(INT64_MIN, -1, 0) == 0);
    CHECK(app_fixed_ratio(INT64_MAX, 1, 0) == INT64_MAX);
    CHECK(app_fixed_ratio(INT64_MIN, 10, 1) == INT64_MIN);
    CHECK(app_fixed_ratio(INT64_MAX, 10, 1) == INT64_MAX);
    CHECK(app_fixed_ratio(INT64_MAX, 1, 9) == 0);
    CHECK(app_fixed_ratio(INT64_MIN, 1, 9) == 0);
    CHECK(app_fixed_ratio(INT64_MAX, 5, 1) == 0);
    CHECK(app_fixed_ratio(-INT64_MAX, 5, 1) == 0);
    CHECK(app_fixed_ratio(3689348814741910323LL, 4, 1) == 0);
    CHECK(app_fixed_ratio(-3689348814741910323LL, 4, 1) == INT64_MIN);
    CHECK(app_fixed_ratio(0, INT64_MIN, 9) == 0);
    CHECK(app_fixed_ratio(1, 0, 2) == 0);

    CHECK(app_fixed_rescale(INT64_MAX, 0, 1) == 0);
    CHECK(app_fixed_rescale(INT64_MIN, 0, 1) == 0);
    CHECK(app_fixed_rescale(INT64_MAX / 10, 0, 1) == INT64_MAX / 10 * 10);
    CHECK(app_fixed_rescale(INT64_MIN / 10, 0, 1) == INT64_MIN / 10 * 10);
    CHECK(app_fixed_rescale(INT64_MAX / 10 + 1, 0, 1) == 0);
    CHECK(app_fixed_rescale(INT64_MIN / 10 - 1, 0, 1) == 0);
    CHECK(app_fixed_rescale(INT64_MAX, 9, 9) == INT64_MAX);
    CHECK(app_fixed_rescale(INT64_MIN, 9, 9) == INT64_MIN);
    CHECK(app_fixed_rescale(9, 0, 18) == 9000000000000000000LL);
    CHECK(app_fixed_rescale(-9, 0, 18) == -9000000000000000000LL);
    CHECK(app_fixed_rescale(10, 0, 18) == 0);
    CHECK(app_fixed_rescale(-10, 0, 18) == 0);
    CHECK(app_fixed_rescale(1, 0, 19) == 0);
    CHECK(app_fixed_rescale(-1, 0, 19) == 0);
    CHECK(app_fixed_rescale(0, 0, 19) == 0);
    CHECK(app_fixed_rescale(1, INT32_MIN, INT32_MAX) == 0);
    CHECK(app_fixed_rescale(INT64_MIN, INT32_MAX, INT32_MIN) == 0);
    CHECK(app_fixed_rescale(35627, 2, 0) == 356);
    CHECK(app_fixed_rescale(355, 1, 0) == 36);
    CHECK(app_fixed_rescale(-355, 1, 0) == -36);
}

static void test_paces(void)
{
    CHECK(app_seconds_of("30 s", -1) == 30);
    CHECK(app_seconds_of("15 min", -1) == 900);
    CHECK(app_seconds_of("1 h", -1) == 3600);
    CHECK(app_seconds_of("3 hours", -1) == 3 * 3600);
    CHECK(app_seconds_of("1 d", -1) == 86400);
    CHECK(app_seconds_of("45", -1) == 45); /* a number alone is seconds, as the host reads it */
    CHECK(app_seconds_of("Off", -1) == -1);
    CHECK(app_seconds_of("25 h", -1) == -1);     /* more than a day is no pace, as on the host */
    CHECK(app_seconds_of("999999 d", -1) == -1); /* and does not overflow */
    CHECK(app_seconds_of("At start", 0) == 0);
    CHECK(app_seconds_of("", 7) == 7);
    CHECK(app_seconds_of("5 weeks", -1) == -1);
    CHECK(app_seconds_of("1234567 s", -1) == -1); /* past the digits a pace has */

    store_count = 0;
    store_put("every", "5 min");
    CHECK(app_setting_seconds("every", 60) == 300);
    CHECK(app_setting_seconds("missing", 60) == 60);
}

static void test_places(void)
{
    store_count = 0;
    store_put("city", "Saint Petersburg, Saint Petersburg, Russia");
    store_put("town", "Lisbon");
    store_put("long", "\xD0\x9C\xD0\xBE\xD1\x81\xD0\xBA\xD0\xB2\xD0\xB0, Russia");
    char name[32];
    CHECK(app_setting_place("city", name, sizeof name) == 16);
    CHECK_STR(name, "Saint Petersburg");
    CHECK(app_setting_place("town", name, sizeof name) == 6);
    CHECK_STR(name, "Lisbon");
    CHECK(app_setting_place("none", name, sizeof name) == 0 && name[0] == '\0');
    char small[6]; /* two letters of Cyrillic and no half of a third */
    CHECK(app_setting_place("long", small, sizeof small) == 4);
    CHECK_STR(small, "\xD0\x9C\xD0\xBE");
    CHECK(app_setting("city", small, sizeof small) == 0 && small[0] == '\0');
    CHECK(app_setting_place("city", small, sizeof small) == 5);
    CHECK_STR(small, "Saint");
    char no_letter[2] = { 'x', 'x' };
    CHECK(app_setting_place("long", no_letter, sizeof no_letter) == 0);
    CHECK_STR(no_letter, "");
}

static void test_days(void)
{
    CHECK(app_days_from_date(1970, 1, 1) == 0);
    CHECK(app_days_from_date(1969, 12, 31) == -1);
    CHECK(app_days_from_date(2000, 3, 1) == 11017);
    CHECK(app_days_from_date(2026, 11, 16) == 20773);
    CHECK(app_days_from_date(2024, 3, 1) - app_days_from_date(2024, 2, 28) == 2); /* a leap year */
    CHECK(app_days_from_date(2100, 3, 1) - app_days_from_date(2100, 2, 28) == 1); /* a century that is not */
    int wrong = 0;
    for (int32_t days = -800000; days <= 800000; days += 7) {
        int32_t year, month, day;
        app_date_from_days(days, &year, &month, &day);
        wrong += app_days_from_date(year, month, day) != days || month < 1 || month > 12 || day < 1 ||
                 day > 31;
    }
    CHECK(wrong == 0);
}

static void test_centring(void)
{
    /* "abc" takes 30 pixels and has ink from 2 to 26: its middle is at 14, not 15. */
    ink_answers = 1;
    CHECK(app_text_center_x(100, HOST_FONT_TEXT, "abc") == 86);
    /* A host that cannot report the ink: the advance width is centred. */
    ink_answers = 0;
    CHECK(app_text_center_x(100, HOST_FONT_TEXT, "abc") == 85);
    ink_answers = 1;
}

static void test_screens(void)
{
    /* long UP and DOWN go round the screens, on a screen itself only */
    app_nav_t nav = { .screens = 4 };
    CHECK(app_nav_button(&nav, BTN_DOWN_LONG_PRESSED) == APP_NAV_SCREEN && nav.screen == 1);
    CHECK(app_nav_button(&nav, BTN_UP_LONG_PRESSED) == APP_NAV_SCREEN && nav.screen == 0);
    CHECK(app_nav_button(&nav, BTN_UP_LONG_PRESSED) == APP_NAV_SCREEN && nav.screen == 3);
    CHECK(app_nav_button(&nav, BTN_DOWN_LONG_PRESSED) == APP_NAV_SCREEN && nav.screen == 0);
    /* short presses and OK are the application's */
    CHECK(app_nav_button(&nav, BTN_DOWN_PRESSED) == APP_NAV_IGNORED && nav.screen == 0);
    CHECK(app_nav_button(&nav, BTN_OK_PRESSED) == APP_NAV_IGNORED);
    CHECK(app_nav_button(&nav, BTN_OK_LONG_PRESSED) == APP_NAV_IGNORED);
    /* a view over the screen keeps its long presses; BACK closes it, then BACK is the application's */
    CHECK(app_nav_open(&nav, 7) && app_nav_view(&nav) == 7);
    CHECK(app_nav_button(&nav, BTN_DOWN_LONG_PRESSED) == APP_NAV_IGNORED && nav.screen == 0);
    CHECK(app_nav_open(&nav, 8) && app_nav_view(&nav) == 8);
    CHECK(app_nav_button(&nav, BTN_BACK_PRESSED) == APP_NAV_CLOSED && app_nav_view(&nav) == 7);
    CHECK(app_nav_button(&nav, BTN_BACK_PRESSED) == APP_NAV_CLOSED &&
          app_nav_view(&nav) == APP_NAV_ON_SCREEN);
    CHECK(app_nav_button(&nav, BTN_BACK_PRESSED) == APP_NAV_IGNORED);
    for (int32_t view = 0; view < APP_NAV_VIEWS_MAX; view++) {
        CHECK(app_nav_open(&nav, view));
    }
    CHECK(!app_nav_open(&nav, 99) && app_nav_view(&nav) == APP_NAV_VIEWS_MAX - 1);
    /* going to a screen closes the views; a short-press application steps itself */
    app_nav_go(&nav, 2);
    CHECK(nav.screen == 2 && nav.depth == 0);
    CHECK(app_nav_step(&nav, 1) == APP_NAV_SCREEN && nav.screen == 3);
    CHECK(app_nav_step(&nav, 1) == APP_NAV_SCREEN && nav.screen == 0);
    /* one screen: long presses are the application's */
    app_nav_t one = { .screens = 1 };
    CHECK(app_nav_button(&one, BTN_DOWN_LONG_PRESSED) == APP_NAV_IGNORED &&
          app_nav_step(&one, 1) == APP_NAV_IGNORED);
    app_nav_t none = { 0 };
    CHECK(app_nav_button(&none, BTN_UP_LONG_PRESSED) == APP_NAV_IGNORED);
    /* a session of another shape or an app whose screens shrank is made valid */
    app_nav_t loaded = { .screens = 9, .screen = 8, .depth = 12 };
    app_nav_check(&loaded, 3);
    CHECK(loaded.screens == 3 && loaded.screen == 0 && loaded.depth == 0);
    loaded.screen = 2;
    app_nav_check(&loaded, 3);
    CHECK(loaded.screen == 2);
    /* views over a screen that is gone go with it; over a screen that stays they stay */
    app_nav_t gone = { .screens = 4, .screen = 3, .depth = 1, .views = { 7 } };
    app_nav_check(&gone, 2);
    CHECK(gone.screen == 0 && gone.depth == 0 && app_nav_view(&gone) == APP_NAV_ON_SCREEN);
    app_nav_t stays = { .screens = 4, .screen = 1, .depth = 1, .views = { 7 } };
    app_nav_check(&stays, 2);
    CHECK(stays.screen == 1 && app_nav_view(&stays) == 7);
}

static void test_screen_title(void)
{
    app_nav_t nav = { .screens = 4, .screen = 1 };
    drawn_count = 0;
    CHECK(app_nav_draw_title(&nav, "Network", true) == HOST_UI_MARGIN + 24);
    CHECK(drawn_count == 2 && !strcmp(drawn[0], "Network") && drawn_x[0] == HOST_UI_MARGIN);
    CHECK(!strcmp(drawn[1], "2/4") && drawn_style[1] == HOST_UI_CAPTION &&
          drawn_x[1] == 400 - HOST_UI_MARGIN - 30);
    /* the count stands on the title's baseline */
    CHECK(drawn_y[0] == HOST_UI_MARGIN && drawn_y[1] == HOST_UI_MARGIN + 19 - 11);
    /* hidden: no count; neither title nor count: nothing drawn, and no space taken */
    drawn_count = 0;
    CHECK(app_nav_draw_title(&nav, "Network", false) == HOST_UI_MARGIN + 24 && drawn_count == 1);
    drawn_count = 0;
    CHECK(app_nav_draw_title(&nav, NULL, false) == 0 && drawn_count == 0);
    drawn_count = 0;
    CHECK(app_nav_draw_title(&nav, "", true) == 0 && drawn_count == 0);
    CHECK(header_calls == 0);
    CHECK(app_nav_set_header(&nav, NULL, true) == HOST_OK && !strcmp(header_text, "2/4"));
    app_nav_t one = { .screens = 1 };
    drawn_count = 0;
    CHECK(app_nav_draw_title(&one, NULL, true) == 0 && drawn_count == 0);
    app_nav_t many = { .screens = 12, .screen = 9 };
    drawn_count = 0;
    app_nav_set_header(&many, "", true);
    CHECK(!strcmp(header_text, "10/12"));
    app_nav_t most = { .screens = 500, .screen = 98 };
    drawn_count = 0;
    app_nav_set_header(&most, "", true);
    CHECK(!strcmp(header_text, "99/99"));
    CHECK(app_nav_set_header(&nav, "Panormos", true) == HOST_OK && !strcmp(header_text, "2/4 Panormos"));
    app_nav_go(&nav, 2);
    app_nav_set_header(&nav, "Panormos", true);
    CHECK(!strcmp(header_text, "3/4 Panormos"));
    /* Focus restores the same count even though navigation has not changed. */
    header_text[0] = '\0';
    int32_t calls_before_focus = header_calls;
    app_nav_set_header(&nav, "Panormos", true);
    CHECK(header_calls == calls_before_focus + 1 && !strcmp(header_text, "3/4 Panormos"));
    app_nav_open(&nav, 0);
    app_nav_set_header(&nav, "Panormos", true);
    CHECK(!strcmp(header_text, "Panormos"));
    app_nav_button(&nav, BTN_BACK_PRESSED);
    app_nav_set_header(&nav, "Panormos", true);
    CHECK(!strcmp(header_text, "3/4 Panormos"));
    app_nav_set_header(&nav, "Panormos", false);
    CHECK(!strcmp(header_text, "Panormos"));
    app_nav_set_header(&one, "Panormos", true);
    CHECK(!strcmp(header_text, "Panormos"));
    app_nav_set_header(&one, NULL, true);
    CHECK(!strcmp(header_text, ""));
    app_nav_set_header(&one, " ", true);
    CHECK(!strcmp(header_text, " "));
    app_nav_set_header(&nav, " ", true);
    CHECK(!strcmp(header_text, "3/4"));
    /* The byte limit never splits a place's UTF-8 character. Width cutting is the OS's. */
    char long_place[HOST_HEADER_TEXT_MAX + 5];
    memset(long_place, 'a', 58);
    memcpy(long_place + 58, "\xD0\xAF\0", 3);
    app_nav_set_header(&nav, long_place, true);
    CHECK(strlen(header_text) == 62 && header_text[61] == 'a');
    app_nav_set_header(&nav, "", false);
    CHECK(!strcmp(header_text, ""));
}

static void test_complete_durations(void)
{
    CHECK(app_seconds_of("0 seconds", -1) == 0);
    CHECK(app_seconds_of("30 seconds", -1) == 30);
    CHECK(app_seconds_of("2 minutes", -1) == 120);
    CHECK(app_seconds_of("1 hour", -1) == 3600);
    CHECK(app_seconds_of("1 day", -1) == 86400);
    CHECK(app_seconds_of("30 s!", -1) == -1);
    CHECK(app_seconds_of("30 smuggled", -1) == -1);
    CHECK(app_seconds_of("30 minutes!", -1) == -1);
}

int main(void)
{
    test_complete_durations();
    test_screens();
    test_screen_title();
    char filled[8] = "before";
    CHECK(app_text_fill("value", NULL, 0, filled, sizeof filled) == 5);
    CHECK_STR(filled, "value");
    CHECK(app_text_fill("value", NULL, 0, filled, 3) == 2);
    CHECK_STR(filled, "va");
    CHECK(app_text_fill("value", NULL, 0, filled, 1) == 0 && filled[0] == 0);
    int32_t previous_calls = fill_calls;
    CHECK(app_text_fill(NULL, NULL, -1, NULL, 0) == 0 && fill_calls == previous_calls);
    CHECK(app_text_fill("value", NULL, 0, NULL, 1) == HOST_ERR_ARGUMENT);
    CHECK(app_text_fill("value", NULL, 0, filled, -1) == HOST_ERR_ARGUMENT);
    CHECK(app_text_fill(NULL, NULL, 0, filled, sizeof filled) == HOST_ERR_ARGUMENT && filled[0] == 0);
    fill_result = HOST_ERR_FAILED;
    CHECK(app_text_fill("value", NULL, 0, filled, sizeof filled) == HOST_ERR_FAILED && filled[0] == 0);
    fill_result = HOST_OK;
    test_text();
    test_paces();
    test_fixed_numbers_at_the_edges();
    test_session();
    test_cells_in_one_size();
    test_places();
    test_days();
    test_centring();
    REPORT();
}
