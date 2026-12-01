/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include <string.h>
#include <stdlib.h>

#include "app_manifest.h"
#include "poll_schedule.h"
#include "text_template.h"
#include "tinytest.h"

/* ---- polls in the manifest ---- */

#define MANIFEST_START "{\"name\":\"a\",\"title\":\"T\",\"abi\":3,\"polls\":"

static void test_polls_in_the_manifest(void)
{
    static const char json[] = MANIFEST_START
        "[{\"url\":\"http://10.0.0.2:32400/status\",\"every\":15,"
        "\"headers\":{\"Accept\":\"application/json\",\"X-Token\":\"{{token}}\"}},"
        "{\"url\":\"https://example.org/x\",\"every\":3600}]}";
    app_manifest_t manifest;
    CHECK(app_manifest_parse(json, &manifest) == APP_MANIFEST_OK);
    CHECK(manifest.poll_count == 2);
    CHECK(manifest.poll_every_s[0] == 15 && manifest.poll_every_s[1] == 3600);

    app_poll_t poll;
    CHECK(app_manifest_parse_poll(json, 0, &poll) == APP_MANIFEST_OK);
    CHECK_STR(poll.url, "http://10.0.0.2:32400/status");
    CHECK(poll.every_s == 15 && poll.header_count == 2);
    CHECK_STR(poll.headers[0].name, "Accept");
    CHECK_STR(poll.headers[1].value, "{{token}}");

    CHECK(app_manifest_parse_poll(json, 1, &poll) == APP_MANIFEST_OK);
    CHECK_STR(poll.url, "https://example.org/x");
    CHECK(poll.header_count == 0 && poll.method == 0 && poll.body[0] == '\0');

    /* a number that is not there */
    CHECK(app_manifest_parse_poll(json, 2, &poll) == APP_MANIFEST_BAD_POLL);
    CHECK(app_manifest_parse_poll(json, -1, &poll) == APP_MANIFEST_BAD_POLL);
}

static app_manifest_result_t parse_polls(const char *polls)
{
    char json[1024];
    strcpy(json, MANIFEST_START);
    strcat(json, polls);
    strcat(json, "}");
    app_manifest_t manifest;
    return app_manifest_parse(json, &manifest);
}

static void test_bad_polls(void)
{
    CHECK(parse_polls("[]") == APP_MANIFEST_OK);
    CHECK(parse_polls("{}") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[5]") == APP_MANIFEST_BAD_POLL);
    /* the url: http or https; without one the poll is a refresh poll and describes no request */
    CHECK(parse_polls("[{\"every\":15}]") == APP_MANIFEST_OK);
    CHECK(parse_polls("[{\"manual\":true}]") == APP_MANIFEST_OK);
    CHECK(parse_polls("[{}]") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"every\":15,\"method\":\"POST\"}]") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"every\":15,\"body\":\"x\"}]") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"every\":15,\"headers\":{}}]") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"every\":15,\"pick\":[\"a\"]}]") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"every\":15,\"format\":\"json\"}]") == APP_MANIFEST_BAD_POLL);
    {
        char json[256];
        strcpy(json, MANIFEST_START);
        strcat(json, "[{\"url\":\"http://x/\",\"every\":15},{\"every\":60}]}");
        app_manifest_t manifest;
        CHECK(app_manifest_parse(json, &manifest) == APP_MANIFEST_OK);
        CHECK(manifest.refresh_polls == 2 && manifest.poll_every_s[1] == 60);
    }
    CHECK(parse_polls("[{\"url\":\"ftp://x/y\",\"every\":15}]") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"url\":\"example.org\",\"every\":15}]") == APP_MANIFEST_BAD_POLL);
    /* every: there, a number, ten seconds to a day */
    CHECK(parse_polls("[{\"url\":\"http://x/\"}]") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"url\":\"http://x/\",\"every\":\"15\"}]") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"url\":\"http://x/\",\"every\":9}]") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"url\":\"http://x/\",\"every\":10}]") == APP_MANIFEST_OK);
    CHECK(parse_polls("[{\"url\":\"http://x/\",\"every\":86400}]") == APP_MANIFEST_OK);
    CHECK(parse_polls("[{\"url\":\"http://x/\",\"every\":86401}]") == APP_MANIFEST_BAD_POLL);
    /* headers: an object of strings, four at most */
    CHECK(parse_polls("[{\"url\":\"http://x/\",\"every\":15,\"headers\":[]}]") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"url\":\"http://x/\",\"every\":15,\"headers\":{\"A\":1}}]") ==
          APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"url\":\"http://x/\",\"every\":15,"
                      "\"headers\":{\"A\":\"1\",\"B\":\"2\",\"C\":\"3\",\"D\":\"4\"}}]") == APP_MANIFEST_OK);
    CHECK(parse_polls("[{\"url\":\"http://x/\",\"every\":15,"
                      "\"headers\":{\"A\":\"1\",\"B\":\"2\",\"C\":\"3\",\"D\":\"4\",\"E\":\"5\"}}]") ==
          APP_MANIFEST_BAD_POLL);
    /* five polls */
    CHECK(parse_polls("[{\"url\":\"http://x/\",\"every\":15},{\"url\":\"http://x/\",\"every\":15},"
                      "{\"url\":\"http://x/\",\"every\":15},{\"url\":\"http://x/\",\"every\":15},"
                      "{\"url\":\"http://x/\",\"every\":15}]") == APP_MANIFEST_BAD_POLL);
}

/* ---- {{key}} ---- */

static bool settings_value(void *context, const char *key, char *value, size_t value_size)
{
    (void)context;
    const char *found = strcmp(key, "token") == 0     ? "s3cret"
                        : strcmp(key, "server") == 0  ? "10.0.0.2"
                        : strcmp(key, "empty") == 0   ? ""
                        : strcmp(key, "base") == 0    ? "http://10.0.0.2:8123"
                        : strcmp(key, "city") == 0    ? "New York&x=1/~a"
                        : strcmp(key, "evil") == 0    ? "x\r\nHost: other"
                        : strcmp(key, "tickers") == 0 ? "AAPL\nBRK.B\nA&B"
                                                      : NULL;
    if (found == NULL || strlen(found) >= value_size) {
        return false;
    }
    strcpy(value, found);
    return true;
}

static void test_template_for_a_url(void)
{
    char filled[64];
    /* a value stays one value: what would cut the URL goes in encoded */
    CHECK(text_template_fill_url("http://a/q?c={{city}}&t={{token}}", settings_value, NULL, filled,
                                 sizeof filled));
    CHECK_STR(filled, "http://a/q?c=New%20York%26x%3D1%2F~a&t=s3cret");
    /* the template's own text is the author's and is left alone */
    CHECK(text_template_fill_url("http://a/b c?x={{empty}}", settings_value, NULL, filled, sizeof filled));
    CHECK_STR(filled, "http://a/b c?x=");
    /* the longer text has to fit too */
    char tight[27];
    CHECK(!text_template_fill_url("http://a/?c={{city}}", settings_value, NULL, tight, sizeof tight));
    CHECK_STR(tight, "");
    char just_enough[36];
    CHECK(text_template_fill_url("http://a/?c={{city}}", settings_value, NULL, just_enough,
                                 sizeof just_enough));
    /* a setting the URL begins with is the server itself: it goes in as it is */
    char whole[64];
    CHECK(text_template_fill_url("{{base}}/api?c={{base}}", settings_value, NULL, whole, sizeof whole));
    CHECK_STR(whole, "http://10.0.0.2:8123/api?c=http%3A%2F%2F10.0.0.2%3A8123");
    /* a header is not a URL: there the value goes in as it is */
    CHECK(text_template_fill("{{city}}", settings_value, NULL, filled, sizeof filled));
    CHECK_STR(filled, "New York&x=1/~a");
}

static void test_template(void)
{
    char filled[48];
    CHECK(text_template_fill("plain text", settings_value, NULL, filled, sizeof filled));
    CHECK_STR(filled, "plain text");
    CHECK(text_template_fill("", settings_value, NULL, filled, sizeof filled));
    CHECK_STR(filled, "");

    CHECK(text_template_fill("http://{{server}}/x?t={{token}}", settings_value, NULL, filled, sizeof filled));
    CHECK_STR(filled, "http://10.0.0.2/x?t=s3cret");
    CHECK(text_template_fill("{{token}}", settings_value, NULL, filled, sizeof filled));
    CHECK_STR(filled, "s3cret");
    /* a value with a carriage return in it is no header and no server,
     * whatever its source; in a path it is only bytes, and is inserted
     * encoded. A line feed separates the items of a list: they are inserted
     * joined with commas, never as a line of their own. */
    CHECK(!text_template_fill("Bearer {{evil}}", settings_value, NULL, filled, sizeof filled));
    CHECK(!text_template_fill_url("{{evil}}/api", settings_value, NULL, filled, sizeof filled));
    CHECK(text_template_fill_url("http://a/{{evil}}", settings_value, NULL, filled, sizeof filled));
    CHECK_STR(filled, "http://a/x%0D,Host%3A%20other");
    /* a list: its items, each encoded, with commas between them */
    CHECK(text_template_fill_url("http://a/q?s={{tickers}}", settings_value, NULL, filled, sizeof filled));
    CHECK_STR(filled, "http://a/q?s=AAPL,BRK.B,A%26B");
    CHECK(text_template_fill("X-Symbols: {{tickers}}", settings_value, NULL, filled, sizeof filled));
    CHECK_STR(filled, "X-Symbols: AAPL,BRK.B,A&B");
    CHECK(text_template_fill("a{{empty}}b", settings_value, NULL, filled, sizeof filled));
    CHECK_STR(filled, "ab");

    /* an unset key, braces left open, nothing between them */
    CHECK(!text_template_fill("x{{nope}}", settings_value, NULL, filled, sizeof filled));
    CHECK_STR(filled, "");
    CHECK(!text_template_fill("x{{token", settings_value, NULL, filled, sizeof filled));
    CHECK(!text_template_fill("x{{}}", settings_value, NULL, filled, sizeof filled));
    CHECK(!text_template_fill("{{a_key_far_too_long}}", settings_value, NULL, filled, sizeof filled));

    /* the result has to fit, with its terminator */
    char exact[7];
    CHECK(text_template_fill("{{token}}", settings_value, NULL, exact, sizeof exact));
    CHECK_STR(exact, "s3cret");
    char short_by_one[6];
    CHECK(!text_template_fill("{{token}}", settings_value, NULL, short_by_one, sizeof short_by_one));
    CHECK(!text_template_fill("1234567", settings_value, NULL, exact, sizeof exact));
    CHECK(text_template_fill("123456", settings_value, NULL, exact, sizeof exact));
}

/* ---- the schedule ---- */

static void test_schedule(void)
{
    poll_schedule_t schedule;
    poll_schedule_init(&schedule);
    CHECK(poll_schedule_next_wanted(&schedule) == NULL);
    CHECK(poll_schedule_pace_ms(&schedule, 0, 0) == 0);

    /* the first runs are spread out */
    uint32_t first_in_ms;
    CHECK(poll_schedule_add(&schedule, 0xA, 0, 60, false, &first_in_ms) && first_in_ms == 0);
    CHECK(poll_schedule_add(&schedule, 0xB, 0, 15, false, &first_in_ms) && first_in_ms == 2000);
    CHECK(poll_schedule_add(&schedule, 0xB, 1, 900, false, &first_in_ms) && first_in_ms == 4000);
    CHECK(poll_schedule_pace_ms(&schedule, 0xA, 0) == 60000);
    CHECK(poll_schedule_pace_ms(&schedule, 0xB, 0) == 15000);

    /* nothing is wanted until its time comes; then the one waiting longest first */
    CHECK(poll_schedule_next_wanted(&schedule) == NULL);
    CHECK(poll_schedule_want(&schedule, 0xB, 0));
    CHECK(poll_schedule_want(&schedule, 0xA, 0));
    CHECK(poll_schedule_want(&schedule, 0xB, 0)); /* wanted already: keeps its place */
    const poll_entry_t *next = poll_schedule_next_wanted(&schedule);
    CHECK(next != NULL && next->app == 0xB && next->poll == 0);
    /* not answered yet - no network, say: it stays the next */
    CHECK(poll_schedule_next_wanted(&schedule) == next);
    poll_schedule_answered(&schedule, 0xB, 0);
    next = poll_schedule_next_wanted(&schedule);
    CHECK(next != NULL && next->app == 0xA);
    poll_schedule_answered(&schedule, 0xA, 0);
    CHECK(poll_schedule_next_wanted(&schedule) == NULL);
    CHECK(!poll_schedule_want(&schedule, 0xC, 0));
    CHECK(!poll_schedule_want(&schedule, 0xA, 1));
}

static void test_schedule_hurry(void)
{
    poll_schedule_t schedule;
    uint32_t        first_in_ms;
    poll_schedule_init(&schedule);
    poll_schedule_add(&schedule, 0xA, 0, 600, false, &first_in_ms);
    poll_schedule_add(&schedule, 0xB, 0, 600, false, &first_in_ms);
    poll_schedule_add(&schedule, 0xB, 1, 900, false, &first_in_ms);
    /* the settings of one application changed: its polls, and only its */
    poll_schedule_want_of(&schedule, 0xB);
    int                 asked = 0;
    const poll_entry_t *next;
    while ((next = poll_schedule_next_wanted(&schedule)) != NULL) {
        CHECK(next->app == 0xB && next->poll == asked);
        poll_schedule_answered(&schedule, next->app, next->poll);
        asked++;
    }
    CHECK(asked == 2);
    /* Only the failed poll is retried; due work coalesces with it. */
    poll_schedule_network_failed(&schedule, 0xA, 0);
    poll_schedule_want(&schedule, 0xA, 0);
    poll_schedule_network_is_back(&schedule);
    poll_schedule_network_is_back(&schedule);
    asked = 0;
    while ((next = poll_schedule_next_wanted(&schedule)) != NULL) {
        poll_schedule_answered(&schedule, next->app, next->poll);
        asked++;
    }
    CHECK(asked == 1);
}

static void test_pace(void)
{
    poll_schedule_t schedule;
    uint32_t        first_in_ms;
    bool            is_another = false;
    poll_schedule_init(&schedule);
    poll_schedule_add(&schedule, 0xA, 0, 600, false, &first_in_ms);
    /* the server said when to come again */
    CHECK(poll_schedule_set_interval(&schedule, 0xA, 0, 3600, &is_another) && is_another);
    CHECK(poll_schedule_pace_ms(&schedule, 0xA, 0) == 3600000);
    /* saying it again moves nothing */
    CHECK(poll_schedule_set_interval(&schedule, 0xA, 0, 3600, &is_another) && !is_another);
    /* the limits of a manifest hold */
    CHECK(!poll_schedule_set_interval(&schedule, 0xA, 0, 1, &is_another));
    CHECK(!poll_schedule_set_interval(&schedule, 0xA, 0, 999999999, &is_another));
    CHECK(poll_schedule_pace_ms(&schedule, 0xA, 0) == 3600000);
    CHECK(poll_schedule_set_interval(&schedule, 0xA, 0, APP_POLL_EVERY_MIN_S, &is_another));
    CHECK(poll_schedule_pace_ms(&schedule, 0xA, 0) == 10000);
    CHECK(poll_schedule_set_interval(&schedule, 0xA, 0, APP_POLL_EVERY_MAX_S, &is_another));
    CHECK(poll_schedule_pace_ms(&schedule, 0xA, 0) == 86400000);
    CHECK(!poll_schedule_set_interval(&schedule, 0xA, 1, 60, &is_another));
    CHECK(!poll_schedule_set_interval(&schedule, 0xC, 0, 60, &is_another));
}

static void test_schedule_is_bounded(void)
{
    poll_schedule_t schedule;
    uint32_t        first_in_ms;
    poll_schedule_init(&schedule);
    for (int i = 0; i < POLL_SCHEDULE_MAX; i++) {
        CHECK(poll_schedule_add(&schedule, i, 0, 60, false, &first_in_ms));
    }
    CHECK(!poll_schedule_add(&schedule, 99, 0, 60, false, &first_in_ms));
}

/* The most applications a device holds, each with the most polls: all scheduled. */
static void test_schedule_holds_every_installed_poll(void)
{
    static poll_schedule_t schedule;
    uint32_t               first_in_ms;
    poll_schedule_init(&schedule);
    for (int app = 1; app <= CATALOG_INSTALLED_MAX; app++) {
        for (int poll = 0; poll < APP_POLLS_MAX; poll++) {
            CHECK(poll_schedule_add(&schedule, app, poll, 60, false, &first_in_ms));
        }
    }
    CHECK(poll_schedule_has(&schedule, CATALOG_INSTALLED_MAX, APP_POLLS_MAX - 1));
    CHECK(poll_schedule_pace_ms(&schedule, CATALOG_INSTALLED_MAX, APP_POLLS_MAX - 1) == 60000);
}

/* A poll_run() put off while its poll's answer is under way keeps its
 * deadline: the end of that run does not set the poll a period away. */
static void test_put_off_poll_run_survives_the_answer(void)
{
    poll_schedule_t schedule;
    uint32_t        first_in_ms;
    poll_schedule_init(&schedule);
    poll_schedule_add(&schedule, 0xA, 0, 86400, false, &first_in_ms);
    poll_schedule_add(&schedule, 0xA, 1, 600, false, &first_in_ms);
    CHECK(!poll_schedule_is_due_soon(&schedule, 0xA, 0));
    /* taken to be asked; its answer calls poll_run() within the second */
    CHECK(poll_schedule_want(&schedule, 0xA, 0));
    poll_schedule_answered(&schedule, 0xA, 0);
    CHECK(poll_schedule_due_soon(&schedule, 0xA, 0));
    CHECK(poll_schedule_is_due_soon(&schedule, 0xA, 0));
    CHECK(!poll_schedule_is_due_soon(&schedule, 0xA, 1));
    /* the put-off run is taken: the run after it sets the period again */
    poll_schedule_answered(&schedule, 0xA, 0);
    CHECK(!poll_schedule_is_due_soon(&schedule, 0xA, 0));
    CHECK(!poll_schedule_due_soon(&schedule, 0xB, 0));
    CHECK(!poll_schedule_is_due_soon(&schedule, 0xB, 0));
}

static void test_pick(void)
{
    static app_poll_t poll;
    const char
        *with_pick = "{\"name\":\"w\",\"title\":\"W\",\"abi\":3,\"polls\":[{\"url\":\"https://a.example/x\","
                     "\"every\":600,\"pick\":[\"current.temperature_2m\",\"daily.weather_code[0]\"]},"
                     "{\"url\":\"http://b.example/y\",\"every\":60}]}";
    app_manifest_t manifest;
    CHECK(app_manifest_parse(with_pick, &manifest) == APP_MANIFEST_OK);
    CHECK(app_manifest_parse_poll(with_pick, 0, &poll) == APP_MANIFEST_OK);
    CHECK(poll.pick_count == 2);
    CHECK_STR(poll.pick[0], "current.temperature_2m");
    CHECK_STR(poll.pick[1], "daily.weather_code[0]");
    /* no "pick": the answer goes to the application as it comes */
    CHECK(app_manifest_parse_poll(with_pick, 1, &poll) == APP_MANIFEST_OK && poll.pick_count == 0);

    const char *bad[] = {
        "{\"name\":\"w\",\"title\":\"W\",\"abi\":3,\"polls\":[{\"url\":\"http://a/"
        "x\",\"every\":60,\"pick\":\"a.b\"}]}",
        "{\"name\":\"w\",\"title\":\"W\",\"abi\":3,\"polls\":[{\"url\":\"http://a/"
        "x\",\"every\":60,\"pick\":[1]}]}",
        "{\"name\":\"w\",\"title\":\"W\",\"abi\":3,\"polls\":[{\"url\":\"http://a/"
        "x\",\"every\":60,\"pick\":[\"\"]}]}",
        ("{\"name\":\"w\",\"title\":\"W\",\"abi\":3,\"polls\":[{\"url\":\"http://a/"
         "x\",\"every\":60,\"pick\":["
         "\"0123456789012345678901234567890123456789012345678901234567890123\"]}]}"),
    };
    for (int i = 0; i < 4; i++) {
        CHECK(app_manifest_parse(bad[i], &manifest) == APP_MANIFEST_BAD_POLL);
    }

    /* lists: "[*]" once in a path, and a poll that goes over a list setting */
#define LIST_SETTINGS                                                                                        \
    "\"settings\":[{\"key\":\"t\",\"type\":\"list\",\"title\":\"Tickers\"},"                                 \
    "{\"key\":\"x\",\"type\":\"text\",\"title\":\"X\"}]"
    const char *each =
        "{\"name\":\"w\",\"title\":\"W\",\"abi\":3," LIST_SETTINGS ",\"polls\":[{\"url\":"
        "\"https://q.example/chart/{{t}}\",\"every\":600,\"each\":\"t\",\"pick\":[\"c[*]\",\"m.n\"]}]}";
    CHECK(app_manifest_parse(each, &manifest) == APP_MANIFEST_OK);
    CHECK(app_manifest_parse_poll(each, 0, &poll) == APP_MANIFEST_OK);
    CHECK_STR(poll.each_key, "t");
    CHECK_STR(poll.pick[0], "c[*]");
    const char *bad_lists[] = {
        /* two "[*]" in one path */
        "{\"name\":\"w\",\"title\":\"W\",\"abi\":3,\"polls\":[{\"url\":\"http://a/x\",\"every\":60,"
        "\"pick\":[\"a[*].b[*]\"]}]}",
        /* "each" of a setting that is no list, and of none */
        "{\"name\":\"w\",\"title\":\"W\",\"abi\":3," LIST_SETTINGS ",\"polls\":[{\"url\":"
        "\"http://a/{{x}}\",\"every\":60,\"each\":\"x\"}]}",
        "{\"name\":\"w\",\"title\":\"W\",\"abi\":3," LIST_SETTINGS ",\"polls\":[{\"url\":"
        "\"http://a/{{t}}\",\"every\":60,\"each\":\"nope\"}]}",
    };
    for (int i = 0; i < 3; i++) {
        CHECK(app_manifest_parse(bad_lists[i], &manifest) == APP_MANIFEST_BAD_POLL);
    }
    /* two polls over lists: each makes one request at a time */
    CHECK(app_manifest_parse("{\"name\":\"w\",\"title\":\"W\",\"abi\":3," LIST_SETTINGS ",\"polls\":"
                             "[{\"url\":\"http://a/{{t}}\",\"every\":60,\"each\":\"t\"},{\"url\":"
                             "\"http://b/{{t}}\",\"every\":60,\"each\":\"t\"}]}",
                             &manifest) == APP_MANIFEST_OK);

    /* one list, several sources: a poll takes the items of its prefix, without it; the one
     * without a prefix takes what no other claims */
    const char *sources = "{\"name\":\"w\",\"title\":\"W\",\"abi\":3," LIST_SETTINGS ",\"polls\":["
                          "{\"url\":\"http://y/{{t}}\",\"every\":60,\"each\":\"t\"},"
                          "{\"url\":\"http://m/{{t}}\",\"every\":60,\"each\":\"t\",\"prefix\":\"MOEX:\"},"
                          "{\"url\":\"http://s/{{t}}\",\"every\":60,\"each\":\"t\",\"prefix\":\"SPB:\"}]}";
    CHECK(app_manifest_parse(sources, &manifest) == APP_MANIFEST_OK);
    const char *value;
    CHECK(app_manifest_parse_poll(sources, 0, &poll) == APP_MANIFEST_OK && poll.each_other_count == 2);
    CHECK(app_manifest_poll_matches(&poll, "AAPL", &value) && strcmp(value, "AAPL") == 0);
    CHECK(app_manifest_poll_matches(&poll, "7203.T", &value));
    CHECK(!app_manifest_poll_matches(&poll, "MOEX:SBER", &value));
    CHECK(!app_manifest_poll_matches(&poll, "SPB:SPBE", &value));
    CHECK(app_manifest_parse_poll(sources, 1, &poll) == APP_MANIFEST_OK);
    CHECK_STR(poll.each_prefix, "MOEX:");
    CHECK(app_manifest_poll_matches(&poll, "MOEX:SBER", &value) && strcmp(value, "SBER") == 0);
    CHECK(!app_manifest_poll_matches(&poll, "AAPL", &value));
    CHECK(!app_manifest_poll_matches(&poll, "SPB:SBER", &value));
    CHECK(!app_manifest_poll_matches(&poll, "MOEX:", &value)); /* the prefix alone names nothing */
    CHECK(app_manifest_parse_poll(sources, 2, &poll) == APP_MANIFEST_OK);
    CHECK(app_manifest_poll_matches(&poll, "SPB:SPBE", &value) && strcmp(value, "SPBE") == 0);
    /* a poll of one request takes everything there is, whatever its neighbours */
    CHECK(app_manifest_parse_poll(each, 0, &poll) == APP_MANIFEST_OK && poll.each_other_count == 0);
    CHECK(app_manifest_poll_matches(&poll, "MOEX:SBER", &value));
    /* a prefix needs a list to be of, and has no spaces */
    const char *bad_prefixes[] = {
        "{\"name\":\"w\",\"title\":\"W\",\"abi\":3," LIST_SETTINGS ",\"polls\":[{\"url\":"
        "\"http://a/x\",\"every\":60,\"prefix\":\"MOEX:\"}]}",
        "{\"name\":\"w\",\"title\":\"W\",\"abi\":3," LIST_SETTINGS ",\"polls\":[{\"url\":"
        "\"http://a/{{t}}\",\"every\":60,\"each\":\"t\",\"prefix\":\"M X\"}]}",
        "{\"name\":\"w\",\"title\":\"W\",\"abi\":3," LIST_SETTINGS ",\"polls\":[{\"url\":"
        "\"http://a/{{t}}\",\"every\":60,\"each\":\"t\",\"prefix\":\"\"}]}",
        "{\"name\":\"w\",\"title\":\"W\",\"abi\":3," LIST_SETTINGS ",\"polls\":[{\"url\":"
        "\"http://a/{{t}}\",\"every\":60,\"each\":\"t\",\"prefix\":\"0123456789ABCDEF\"}]}",
    };
    for (int i = 0; i < 4; i++) {
        CHECK(app_manifest_parse(bad_prefixes[i], &manifest) == APP_MANIFEST_BAD_POLL);
    }
}

static void test_floor_and_removal(void)
{
    poll_schedule_t schedule;
    uint32_t        first_in_ms;
    poll_schedule_init(&schedule);
    poll_schedule_add(&schedule, 0xA, 0, 60, false, &first_in_ms);
    poll_schedule_add(&schedule, 0xB, 0, 900, false, &first_in_ms);
    /* saving power: no poll closer to its last than the floor */
    poll_schedule_set_floor(&schedule, 300);
    CHECK(poll_schedule_pace_ms(&schedule, 0xA, 0) == 300000);
    CHECK(poll_schedule_pace_ms(&schedule, 0xB, 0) == 900000);
    /* and the pace it asked for is back with the floor gone */
    poll_schedule_set_floor(&schedule, 0);
    CHECK(poll_schedule_pace_ms(&schedule, 0xA, 0) == 60000);
    /* an application that was removed loses its polls, wanted or not */
    poll_schedule_want_of(&schedule, 0xA);
    poll_schedule_want_of(&schedule, 0xB);
    const int left[] = { 0xB };
    poll_schedule_keep_only(&schedule, left, 1);
    CHECK(!poll_schedule_has(&schedule, 0xA, 0) && poll_schedule_has(&schedule, 0xB, 0));
    const poll_entry_t *next = poll_schedule_next_wanted(&schedule);
    CHECK(next != NULL && next->app == 0xB);
}

static void test_pick_paths(void)
{
    static const char *const GOOD[] = {
        "abcdefghijklmnopqrstuvwxyz12345",
        "a.b.c.d.e.f.g.h",
        "a[0][0][0][0][0][0][*]",
        "[0].a",
    };
    static const char *const BAD[] = {
        "abcdefghijklmnopqrstuvwxyz123456",
        "a.b.c.d.e.f.g.h.i",
        "a[0][0][0][0][0][0][0].b",
        "a..b",
        "a.",
        "a.[0]",
        "a[01]",
        "a[2147483648]",
        "a[*][*]",
        "a[0]b",
        "a]",
    };
    app_manifest_t manifest;
    char           json[512];
    for (unsigned group = 0; group < 2; group++) {
        const char *const *paths = group == 0 ? GOOD : BAD;
        unsigned           count = group == 0 ? sizeof GOOD / sizeof GOOD[0] : sizeof BAD / sizeof BAD[0];
        for (unsigned i = 0; i < count; i++) {
            snprintf(json, sizeof json,
                     MANIFEST_START "[{\"url\":\"https://example.org\",\"every\":60,\"pick\":[\"%s\"]}]}",
                     paths[i]);
            CHECK(app_manifest_parse(json, &manifest) ==
                  (group == 0 ? APP_MANIFEST_OK : APP_MANIFEST_BAD_POLL));
        }
    }
}

static void test_setting_interval_restored(void)
{
    poll_schedule_t schedule;
    poll_schedule_init(&schedule);
    uint32_t first_in_ms;
    bool     changed = false;
    CHECK(poll_schedule_add(&schedule, 1, 0, 900, false, &first_in_ms));
    CHECK(poll_schedule_set_interval(&schedule, 1, 0, 3600, &changed));
    uint32_t restored = poll_schedule_normalize_interval(app_manifest_interval_seconds("1 s"));
    CHECK(restored == APP_POLL_EVERY_MIN_S);
    CHECK(poll_schedule_set_interval(&schedule, 1, 0, restored, &changed) && changed);
    CHECK(poll_schedule_pace_ms(&schedule, 1, 0) == APP_POLL_EVERY_MIN_S * 1000);
    CHECK(poll_schedule_normalize_interval(0) == 0);
    CHECK(poll_schedule_normalize_interval(900) == 900);
    CHECK(poll_schedule_normalize_interval(UINT32_MAX) == APP_POLL_EVERY_MAX_S);
}

static void test_queued_destination_after_settings_change(void)
{
    const char *manifest =
        "{\"hosts\":[\"{{base}}\"],\"settings\":[{\"key\":\"base\",\"type\":\"url\",\"title\":\"Server\"}]}";
    app_poll_t *request = calloc(1, sizeof *request);
    CHECK(request != NULL);
    request->header_count = 1;
    strcpy(request->headers[0].name, "Authorization");
    strcpy(request->headers[0].value, "Bearer {{token}}");
    /* The queued, expanded URL still names the old server. Current KV
     * names another: the new token must not reach the old destination. */
    strcpy(request->body, "{{token}}");
    strcpy(request->url, "http://old.example/api");
    char url[APP_URL_MAX + 1];
    CHECK(text_template_prepare_request(request, manifest, settings_value, NULL, url, sizeof url) ==
          TEXT_REQUEST_NOT_ALLOWED);
    CHECK_STR(request->headers[0].value, "Bearer {{token}}");
    CHECK_STR(request->body, "{{token}}");
    strcpy(request->url, "http://10.0.0.2:8123/api");
    CHECK(text_template_prepare_request(request, manifest, settings_value, NULL, url, sizeof url) ==
          TEXT_REQUEST_READY);
    CHECK_STR(url, "http://10.0.0.2:8123/api");
    CHECK_STR(request->headers[0].value, "Bearer s3cret");
    CHECK_STR(request->body, "s3cret");
    strcpy(request->url, "http://10.0.0.2:8123/api?literal={{evil}}");
    CHECK(text_template_prepare_request(request, manifest, settings_value, NULL, url, sizeof url) ==
          TEXT_REQUEST_READY);
    CHECK_STR(url, "http://10.0.0.2:8123/api?literal={{evil}}");
    /* Undeclared KV keys are allowed in templates; invalid header bytes
     * are still refused at use, whatever their source. */
    strcpy(request->headers[0].value, "{{evil}}");
    CHECK(text_template_prepare_request(request, manifest, settings_value, NULL, url, sizeof url) ==
          TEXT_REQUEST_NOT_READY);
    /* A link saved empty: there is no address to ask, and nothing is refused as not allowed. */
    request->header_count = 0;
    request->url[0] = '\0';
    CHECK(text_template_prepare_request(request, manifest, settings_value, NULL, url, sizeof url) ==
          TEXT_REQUEST_NOT_READY);
    CHECK(text_template_prepare_request(request, NULL, settings_value, NULL, url, sizeof url) ==
          TEXT_REQUEST_NOT_READY);
    free(request);
}

static void test_poll_methods_and_body_limits(void)
{
    const char    *methods[] = { "GET", "POST", "PUT", "DELETE", "PATCH", "HEAD", "PROPFIND", "REPORT" };
    char           json[2048], body[APP_POLL_BODY_MAX + 2];
    app_manifest_t manifest;
    app_poll_t     poll;
    for (unsigned index = 0; index < sizeof methods / sizeof methods[0]; index++) {
        snprintf(json, sizeof json,
                 MANIFEST_START
                 "[{\"url\":\"https://example.org\",\"every\":60,\"method\":\"%s\",\"pick\":[\"value\"]}]}",
                 methods[index]);
        CHECK(app_manifest_parse(json, &manifest) == APP_MANIFEST_OK);
        CHECK(app_manifest_parse_poll(json, 0, &poll) == APP_MANIFEST_OK);
        CHECK(poll.method == (int)index && poll.body[0] == '\0' && poll.pick_count == 1);
    }
    const char *bad[] = { "\"get\"", "\"OPTIONS\"", "\"\"", "null", "1", "{}" };
    for (unsigned index = 0; index < sizeof bad / sizeof bad[0]; index++) {
        snprintf(json, sizeof json,
                 MANIFEST_START "[{\"url\":\"https://example.org\",\"every\":60,\"method\":%s}]}",
                 bad[index]);
        CHECK(app_manifest_parse(json, &manifest) == APP_MANIFEST_BAD_POLL);
    }
    CHECK(parse_polls("[{\"url\":\"http://x\",\"every\":60,\"body\":\"\"}]") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"url\":\"http://x\",\"every\":60,\"method\":\"GET\",\"body\":\"x\"}]") ==
          APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"url\":\"http://x\",\"every\":60,\"method\":\"HEAD\",\"body\":\"\"}]") ==
          APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"url\":\"http://x\",\"every\":60,\"method\":\"POST\",\"body\":null}]") ==
          APP_MANIFEST_BAD_POLL);
    memset(body, 'x', APP_POLL_BODY_MAX + 1);
    body[APP_POLL_BODY_MAX] = '\0';
    snprintf(json, sizeof json,
             MANIFEST_START "[{\"url\":\"http://x\",\"every\":60,\"method\":\"POST\",\"body\":\"%s\"}]}",
             body);
    CHECK(app_manifest_parse(json, &manifest) == APP_MANIFEST_OK);
    CHECK(app_manifest_parse_poll(json, 0, &poll) == APP_MANIFEST_OK);
    CHECK(strlen(poll.body) == APP_POLL_BODY_MAX);
    body[APP_POLL_BODY_MAX] = 'x';
    body[APP_POLL_BODY_MAX + 1] = '\0';
    snprintf(json, sizeof json,
             MANIFEST_START "[{\"url\":\"http://x\",\"every\":60,\"method\":\"POST\",\"body\":\"%s\"}]}",
             body);
    CHECK(app_manifest_parse(json, &manifest) == APP_MANIFEST_BAD_POLL);
}

static bool body_value(void *context, const char *key, char *value, size_t size)
{
    (void)key;
    return snprintf(value, size, "%s", (const char *)context) < (int)size;
}

static void test_body_expansion(void)
{
    char body[APP_POLL_BODY_MAX + 1];
    CHECK(text_template_fill_body("{\"v\":\"{{token}}\"}", body_value, "a\"b\\c\nПривет", body, sizeof body));
    CHECK_STR(body, "{\"v\":\"a\"b\\c\nПривет\"}");
    CHECK(!text_template_fill_body("{{token}}", body_value, "bad\rvalue", body, sizeof body));
    CHECK_STR(body, "");
    CHECK(!text_template_fill_body("{{missing}}", settings_value, NULL, body, sizeof body));
    CHECK(!text_template_fill_body("{{token", settings_value, NULL, body, sizeof body));
    char large[APP_POLL_BODY_MAX + 1];
    memset(large, 'x', APP_POLL_BODY_MAX);
    large[APP_POLL_BODY_MAX] = '\0';
    CHECK(text_template_fill_body("{{token}}", body_value, large, body, sizeof body));
    CHECK(strlen(body) == APP_POLL_BODY_MAX);
    CHECK(!text_template_fill_body("x{{token}}", body_value, large, body, sizeof body));
    CHECK_STR(body, "");

    app_poll_t poll = { .header_count = 1 };
    strcpy(poll.url, "https://example.org");
    strcpy(poll.headers[0].value, "{{token}}");
    strcpy(poll.body, "value={{token}}");
    char url[APP_URL_MAX + 1];
    CHECK(text_template_prepare_request(&poll, NULL, body_value, "current", url, sizeof url) ==
          TEXT_REQUEST_READY);
    CHECK_STR(poll.headers[0].value, "current");
    CHECK_STR(poll.body, "value=current");
}

static void test_manual_polls(void)
{
    static const char json[] = MANIFEST_START
        "[{\"url\":\"https://example.test\",\"manual\":true,\"pick\":[\"value\"]}]}";
    app_manifest_t manifest;
    app_poll_t     poll;
    CHECK(app_manifest_parse(json, &manifest) == APP_MANIFEST_OK);
    CHECK(app_manifest_poll_is_manual(&manifest, 0) && manifest.poll_every_s[0] == 0);
    CHECK(app_manifest_parse_poll(json, 0, &poll) == APP_MANIFEST_OK);
    CHECK(poll.manual && poll.pick_count == 1 && poll.every_key[0] == '\0');
    CHECK(parse_polls("[{\"url\":\"http://x\",\"manual\":true,\"every\":60}]") == APP_MANIFEST_OK);
    CHECK(parse_polls("[{\"url\":\"http://x\",\"manual\":false}]") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"url\":\"http://x\",\"manual\":1,\"every\":60}]") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"url\":\"http://x\",\"manual\":null}]") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"url\":\"http://x\",\"manual\":true,\"every\":null}]") == APP_MANIFEST_BAD_POLL);
    CHECK(parse_polls("[{\"url\":\"http://x\",\"manual\":true,\"every\":10.5}]") == APP_MANIFEST_BAD_POLL);
    poll_schedule_t schedule;
    poll_schedule_init(&schedule);
    uint32_t first_ms;
    CHECK(poll_schedule_add(&schedule, 1, 0, 0, true, &first_ms));
    poll_schedule_set_floor(&schedule, 300);
    CHECK(poll_schedule_pace_ms(&schedule, 1, 0) == 0);
    poll_schedule_want_of(&schedule, 1);
    poll_schedule_network_is_back(&schedule);
    CHECK(poll_schedule_next_wanted(&schedule) == NULL);
    CHECK(poll_schedule_want(&schedule, 1, 0));
    CHECK(poll_schedule_want(&schedule, 1, 0));
    CHECK(poll_schedule_next_wanted(&schedule)->poll == 0);
    poll_schedule_answered(&schedule, 1, 0);
    poll_schedule_network_failed(&schedule, 1, 0);
    poll_schedule_network_is_back(&schedule);
    CHECK(poll_schedule_next_wanted(&schedule) != NULL);
    poll_schedule_answered(&schedule, 1, 0);
    poll_schedule_network_is_back(&schedule);
    CHECK(poll_schedule_next_wanted(&schedule) == NULL);
    bool changed = false;
    CHECK(!poll_schedule_set_interval(&schedule, 1, 0, 60, &changed));
}

int main(void)
{
    test_manual_polls();
    test_poll_methods_and_body_limits();
    test_body_expansion();
    test_queued_destination_after_settings_change();
    test_setting_interval_restored();
    test_pick_paths();
    test_floor_and_removal();
    test_polls_in_the_manifest();
    test_bad_polls();
    test_template();
    test_schedule();
    test_schedule_is_bounded();
    test_schedule_holds_every_installed_poll();
    test_put_off_poll_run_survives_the_answer();
    test_pick();
    test_schedule_hurry();
    test_template_for_a_url();
    test_pace();
    REPORT();
}
