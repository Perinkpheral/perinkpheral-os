/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * The device's settings store (firmware/main/settings.c) on the in-memory NVS: what is
 * stored comes back after a restart, what is refused leaves the store as it was, and a
 * damaged value costs only itself.
 */
#include <string.h>

#include "nvs_fake.h"
#include "tinytest.h"

#include "../../main/settings.c"

static const char ID[APPCONF_DEVICE_ID_SIZE] = "a1b2";

/* A restart: the published settings are what the store gives. */
static appconf_t restarted(void)
{
    settings_start(ID);
    appconf_t now;
    settings_read(&now);
    return now;
}

static appconf_t defaults(void)
{
    appconf_t expected;
    appconf_defaults(&expected, ID);
    appconf_derive(&expected, ID);
    return expected;
}

static void test_fresh_device_has_defaults(void)
{
    nvs_fake_reset();
    appconf_t now = restarted(), expected = defaults();
    CHECK(memcmp(&now, &expected, sizeof now) == 0);
    CHECK(nvs_fake_writes() == 0);
}

static void test_a_change_survives_a_restart(void)
{
    nvs_fake_reset();
    settings_start(ID);
    appconf_t wanted;
    settings_read(&wanted);
    strcpy(wanted.device_name, "Desk");
    strcpy(wanted.wifi_ssid, "Paper");
    strcpy(wanted.wifi_password, "long enough");
    strcpy(wanted.language, "ru");
    wanted.menu_idle_min = 7;
    char problem[APPCONF_PROBLEM_MAX] = "";
    bool restart = false;
    CHECK(settings_change(&wanted, problem, sizeof problem, &restart) == SETTINGS_CHANGED);
    CHECK(restart); /* the name, the network and the language need one */
    appconf_t now = restarted();
    CHECK_STR(now.device_name, "Desk");
    CHECK_STR(now.wifi_ssid, "Paper");
    CHECK_STR(now.wifi_password, "long enough");
    CHECK_STR(now.language, "ru");
    CHECK(now.menu_idle_min == 7);
    CHECK(nvs_fake_open_handles() == 0);
}

static void test_an_invalid_change_writes_nothing(void)
{
    nvs_fake_reset();
    settings_start(ID);
    appconf_t wanted;
    settings_read(&wanted);
    wanted.menu_idle_min = APPCONF_MENU_IDLE_MIN_MOST + 1;
    char problem[APPCONF_PROBLEM_MAX] = "";
    CHECK(settings_change(&wanted, problem, sizeof problem, NULL) == SETTINGS_INVALID);
    CHECK(problem[0] != '\0');
    CHECK(nvs_fake_writes() == 0);
    appconf_t now;
    settings_read(&now);
    CHECK(now.menu_idle_min != wanted.menu_idle_min);
}

static void test_settings_by_key(void)
{
    nvs_fake_reset();
    settings_start(ID);
    char problem[APPCONF_PROBLEM_MAX] = "";
    CHECK(settings_set("menu_idle_min", strlen("menu_idle_min"), "12", problem, sizeof problem, NULL) ==
          SETTINGS_CHANGED);
    CHECK(restarted().menu_idle_min == 12);
    /* Unknown keys, invalid values and the keys that change their own way are refused. */
    int writes = nvs_fake_writes();
    CHECK(settings_set("nonsense", strlen("nonsense"), "1", problem, sizeof problem, NULL) ==
          SETTINGS_INVALID);
    CHECK(settings_set("menu_idle_min", strlen("menu_idle_min"), "x", problem, sizeof problem, NULL) ==
          SETTINGS_INVALID);
    CHECK(settings_set("wifi_ssid", strlen("wifi_ssid"), "Other", problem, sizeof problem, NULL) ==
          SETTINGS_INVALID);
    CHECK(nvs_fake_writes() == writes);
    CHECK(restarted().menu_idle_min == 12);
}

static void test_a_failed_write_keeps_the_published_settings(void)
{
    nvs_fake_reset();
    settings_start(ID);
    appconf_t before, wanted;
    settings_read(&before);
    wanted = before;
    wanted.menu_idle_min = 9;
    nvs_fake_faults.commit = ESP_FAIL;
    char problem[APPCONF_PROBLEM_MAX] = "";
    CHECK(settings_change(&wanted, problem, sizeof problem, NULL) == SETTINGS_NOT_STORED);
    appconf_t now;
    settings_read(&now);
    CHECK(now.menu_idle_min == before.menu_idle_min);
    nvs_fake_faults.open = ESP_FAIL;
    CHECK(settings_change(&wanted, problem, sizeof problem, NULL) == SETTINGS_NOT_STORED);
    nvs_fake_faults.open = ESP_OK;
    nvs_fake_faults.commit = ESP_OK;
    nvs_fake_faults.sets_before_full = 3; /* the store fills in the middle of the record */
    CHECK(settings_change(&wanted, problem, sizeof problem, NULL) == SETTINGS_NOT_STORED);
    settings_read(&now);
    CHECK(now.menu_idle_min == before.menu_idle_min);
    CHECK(nvs_fake_open_handles() == 0);
}

static void test_a_damaged_value_costs_only_itself(void)
{
    nvs_fake_reset();
    settings_start(ID);
    appconf_t wanted;
    settings_read(&wanted);
    strcpy(wanted.device_name, "Desk");
    strcpy(wanted.wifi_ssid, "Paper");
    strcpy(wanted.wifi_password, "long enough");
    char problem[APPCONF_PROBLEM_MAX] = "";
    CHECK(settings_change(&wanted, problem, sizeof problem, NULL) == SETTINGS_CHANGED);
    /* A string whose CRC fails after nvs_get_str() filled the buffer reads as its default. */
    nvs_fake_faults.corrupt_key = "name";
    appconf_t now = restarted(), expected = defaults();
    CHECK_STR(now.device_name, expected.device_name);
    CHECK_STR(now.wifi_ssid, "Paper");
    nvs_fake_faults.corrupt_key = NULL;
    /* A number an older firmware allowed and this one does not: that setting only. */
    nvs_fake_put_u8(NVS_DEFAULT_PART_NAME, CFG_NS, "font", 200);
    now = restarted();
    CHECK(now.font == expected.font);
    CHECK_STR(now.wifi_ssid, "Paper");
    CHECK_STR(now.device_name, "Desk");
}

static void test_flash_init_erases_once_when_it_must(void)
{
    nvs_fake_reset();
    nvs_fake_put_u8(NVS_DEFAULT_PART_NAME, CFG_NS, "font", 1);
    nvs_fake_faults.init = ESP_ERR_NVS_NO_FREE_PAGES;
    settings_nvs_init();
    CHECK(!nvs_fake_has(NVS_DEFAULT_PART_NAME, CFG_NS, "font"));
    nvs_fake_reset();
    nvs_fake_put_u8(NVS_DEFAULT_PART_NAME, CFG_NS, "font", 1);
    settings_nvs_init();
    CHECK(nvs_fake_has(NVS_DEFAULT_PART_NAME, CFG_NS, "font"));
}

static void      test_watchers_see_before_and_after(void);
static int       watched;
static appconf_t watched_before, watched_now;
static void      watcher(const appconf_t *before, const appconf_t *now)
{
    watched++;
    watched_before = *before;
    watched_now = *now;
}

static void test_watchers_see_before_and_after(void)
{
    nvs_fake_reset();
    settings_start(ID);
    s_watcher_count = 0;
    settings_watch(watcher);
    char problem[APPCONF_PROBLEM_MAX] = "";
    CHECK(settings_set("menu_idle_min", strlen("menu_idle_min"), "15", problem, sizeof problem, NULL) ==
          SETTINGS_CHANGED);
    CHECK(watched == 1 && watched_now.menu_idle_min == 15 && watched_before.menu_idle_min != 15);
    CHECK(settings_set("menu_idle_min", strlen("menu_idle_min"), "0", problem, sizeof problem, NULL) ==
          SETTINGS_INVALID);
    CHECK(watched == 1);
    s_watcher_count = 0;
}

static void test_catalog_sources(void)
{
    nvs_fake_reset();
    char sources[CATALOG_SOURCES_TEXT_MAX + 1];
    settings_load_sources(sources, sizeof sources);
    CHECK_STR(sources, CATALOG_OFFICIAL_SOURCE "\n");
    CHECK(settings_save_sources("https://one.example/catalog\nhttps://two.example/c\n") == ESP_OK);
    settings_load_sources(sources, sizeof sources);
    CHECK_STR(sources, CATALOG_OFFICIAL_SOURCE "\nhttps://one.example/catalog\nhttps://two.example/c\n");
    /* Refused: not https, and more than may be added. Nothing changes. */
    int writes = nvs_fake_writes();
    CHECK(settings_save_sources("http://plain.example\n") == ESP_ERR_INVALID_ARG);
    CHECK(settings_save_sources(
              "https://a.example\nhttps://b.example\nhttps://c.example\nhttps://d.example\n") ==
          ESP_ERR_INVALID_ARG);
    CHECK(nvs_fake_writes() == writes);
    settings_load_sources(sources, sizeof sources);
    CHECK_STR(sources, CATALOG_OFFICIAL_SOURCE "\nhttps://one.example/catalog\nhttps://two.example/c\n");
    /* A stored list that is not valid is dropped; the official source stays. */
    nvs_handle_t handle;
    CHECK(nvs_open(CFG_NS, NVS_READWRITE, &handle) == ESP_OK);
    CHECK(nvs_set_str(handle, KEY_SOURCES, "not a source\n") == ESP_OK);
    nvs_close(handle);
    settings_load_sources(sources, sizeof sources);
    CHECK_STR(sources, CATALOG_OFFICIAL_SOURCE "\n");
}

static void test_last_app_and_menu_order(void)
{
    nvs_fake_reset();
    char name[APPCONF_APP_NAME_MAX + 1];
    settings_load_last_app(name, sizeof name);
    CHECK_STR(name, "");
    settings_save_last_app("clock");
    settings_load_last_app(name, sizeof name);
    CHECK_STR(name, "clock");
    int writes = nvs_fake_writes();
    settings_save_last_app("clock"); /* unchanged: no flash write */
    CHECK(nvs_fake_writes() == writes);

    char order[64];
    settings_load_menu_order(order, sizeof order);
    CHECK_STR(order, "");
    CHECK(settings_save_menu_order("clock\nweather\n") == ESP_OK);
    settings_load_menu_order(order, sizeof order);
    CHECK_STR(order, "clock\nweather\n");
    /* An order too long for the reader's buffer reads as none. */
    char small[4];
    settings_load_menu_order(small, sizeof small);
    CHECK_STR(small, "");

    CHECK(settings_load_app_update_time() == 0);
    CHECK(settings_save_app_update_time(86400));
    CHECK(settings_load_app_update_time() == 86400);
    CHECK(nvs_fake_open_handles() == 0);
}

static void test_application_records(void)
{
    nvs_fake_reset();
    settings_app_record_t record = { .seen = 7 };
    CHECK(settings_load_app_record("clock", &record) && record.seen == 0); /* none yet */
    record = (settings_app_record_t){ .seen = 42, .pace = { 60, 0, 300, 0 } };
    CHECK(settings_save_app_record("clock", &record));
    settings_app_record_t loaded;
    CHECK(settings_load_app_record("clock", &loaded) && memcmp(&loaded, &record, sizeof record) == 0);
    int writes = nvs_fake_writes();
    CHECK(settings_save_app_record("clock", &record)); /* unchanged: no flash write */
    CHECK(nvs_fake_writes() == writes);
    /* A record of another size is malformed: zero, and not overwritten blind. */
    uint8_t short_record[3] = { 1, 2, 3 };
    nvs_fake_put_blob(NVS_DEFAULT_PART_NAME, APPS_NS, "weather", short_record, sizeof short_record);
    CHECK(!settings_load_app_record("weather", &loaded) && loaded.seen == 0);
    CHECK(!settings_save_app_record("weather", &record));
    /* A failed read is not "nothing kept". */
    nvs_fake_faults.open = ESP_FAIL;
    CHECK(!settings_load_app_record("clock", &loaded));
    CHECK(!settings_save_app_record("clock", &(settings_app_record_t){ .seen = 1 }));
    nvs_fake_faults.open = ESP_OK;
    settings_remove_app_record("clock");
    CHECK(settings_load_app_record("clock", &loaded) && loaded.seen == 0);
    settings_remove_app_record("absent"); /* nothing to remove */
    CHECK(nvs_fake_open_handles() == 0);
}

int main(void)
{
    test_fresh_device_has_defaults();
    test_a_change_survives_a_restart();
    test_an_invalid_change_writes_nothing();
    test_settings_by_key();
    test_a_failed_write_keeps_the_published_settings();
    test_a_damaged_value_costs_only_itself();
    test_flash_init_erases_once_when_it_must();
    test_watchers_see_before_and_after();
    test_catalog_sources();
    test_last_app_and_menu_order();
    test_application_records();
    REPORT();
}
