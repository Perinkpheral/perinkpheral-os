/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * The applications' stores (firmware/main/app_kv.c) with the real settings records
 * (settings.c) on the in-memory NVS: values, the 2 KiB promise, empty settings, defaults,
 * what a full partition gives up first, and the host's records of an application.
 */
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "nvs_fake.h"
#include "tinytest.h"

#include "../../main/storage.h"
/* The applications' root, relative: the test runs in a folder of its own. */
#undef STORAGE_APPS_ROOT
#define STORAGE_APPS_ROOT "apps"
static char test_dir[sizeof "/tmp/perink-kv-XXXXXX"];

/* The installed applications are folders under the root; a manifest only for "weather". */
char *app_store_read_manifest(const char *root, const char *name)
{
    (void)root;
    if (strcmp(name, "weather") != 0) {
        return NULL;
    }
    const char *manifest = "{\"name\":\"weather\",\"title\":\"Weather\",\"abi\":3,"
                           "\"settings\":[{\"key\":\"city\",\"title\":\"City\",\"type\":\"text\","
                           "\"default\":\"Lisbon\"}]}";
    char       *copy = malloc(strlen(manifest) + 1);
    strcpy(copy, manifest);
    return copy;
}

#include "../../main/app_kv.c"

static void install(const char *name)
{
    char folder[64];
    snprintf(folder, sizeof folder, STORAGE_APPS_ROOT "/%s", name);
    mkdir(folder, 0700);
}

static void uninstall(const char *name)
{
    char folder[64];
    snprintf(folder, sizeof folder, STORAGE_APPS_ROOT "/%s", name);
    rmdir(folder);
}

static void fresh(void)
{
    nvs_fake_reset();
    app_kv_start();
}

static void test_values(void)
{
    fresh();
    char value[32];
    CHECK(app_kv_get("clock", "zone", value, sizeof value) == HOST_ERR_NOT_FOUND);
    CHECK(app_kv_set("clock", "zone", "UTC0", 4) == HOST_OK);
    CHECK(app_kv_get("clock", "zone", value, sizeof value) == 4 && memcmp(value, "UTC0", 4) == 0);
    CHECK(app_kv_get("clock", "zone", value, 3) == HOST_ERR_NO_SPACE); /* whole or not at all */
    CHECK(app_kv_set("clock", "zone", NULL, 0) == HOST_OK);            /* a length of 0 deletes */
    CHECK(app_kv_get("clock", "zone", value, sizeof value) == HOST_ERR_NOT_FOUND);
    CHECK(app_kv_set("clock", "zone", NULL, 0) == HOST_OK); /* deleting what is not there */
    /* Stores of two applications do not see each other. */
    CHECK(app_kv_set("timer", "zone", "x", 1) == HOST_OK);
    CHECK(app_kv_get("clock", "zone", value, sizeof value) == HOST_ERR_NOT_FOUND);
    CHECK(nvs_fake_open_handles() == 0);
}

static void test_the_promised_total(void)
{
    fresh();
    static uint8_t value[HOST_KV_VALUE_MAX];
    /* Each value costs its bytes in 32-byte entries plus two entries of its own. */
    int32_t fits = 0;
    char    key[16]; /* "k" and any int: gcc checks the whole range */
    for (int i = 0;; i++) {
        snprintf(key, sizeof key, "k%d", i);
        int32_t result = app_kv_set("clock", key, value, 100);
        if (result != HOST_OK) {
            CHECK(result == HOST_ERR_NO_SPACE);
            break;
        }
        fits += (int32_t)app_space_kv_bytes(100);
    }
    CHECK(fits <= HOST_KV_TOTAL_MAX && fits + (int32_t)app_space_kv_bytes(100) > HOST_KV_TOTAL_MAX);
    /* Replacing a value counts the old one out. */
    CHECK(app_kv_set("clock", "k0", value, 100) == HOST_OK);
    /* A refused value changes nothing. */
    int writes = nvs_fake_writes();
    CHECK(app_kv_set("clock", "big", value, HOST_KV_VALUE_MAX) == HOST_ERR_NO_SPACE);
    CHECK(nvs_fake_writes() == writes);
}

static void test_settings_and_defaults(void)
{
    fresh();
    char value[32];
    /* With nothing stored a setting reads as the manifest's default. */
    CHECK(app_kv_get_or_default("weather", "city", value, sizeof value) == 6 &&
          memcmp(value, "Lisbon", 6) == 0);
    CHECK(app_kv_get_or_default("weather", "city", value, 3) == HOST_ERR_NO_SPACE);
    CHECK(app_kv_get_or_default("weather", "units", value, sizeof value) == HOST_ERR_NOT_FOUND);
    CHECK(app_kv_get_or_default("clock", "city", value, sizeof value) ==
          HOST_ERR_NOT_FOUND); /* no manifest */
    /* A user's empty setting overrides the default; kv_set(..., 0) deletes and the default returns. */
    CHECK(app_kv_set_setting("weather", "city", "") == HOST_OK);
    CHECK(app_kv_get_or_default("weather", "city", value, sizeof value) == 0);
    CHECK(app_kv_set("weather", "city", NULL, 0) == HOST_OK);
    CHECK(app_kv_get_or_default("weather", "city", value, sizeof value) == 6);
}

static void test_a_full_partition_gives_up_removed_stores_first(void)
{
    fresh();
    install("clock");
    install("timer");
    CHECK(app_kv_set("clock", "a", "1", 1) == HOST_OK);
    CHECK(app_kv_set("timer", "a", "1", 1) == HOST_OK);
    CHECK(app_kv_set("sys.settings", "a", "1", 1) == HOST_OK);
    CHECK(app_kv_set("gone", "a", "1", 1) == HOST_OK); /* its folder is not there */
    char names[4][APP_NAME_MAX + 1];
    CHECK(app_kv_orphaned(names, 4) == 1 && strcmp(names[0], "gone") == 0);
    nvs_fake_faults.capacity = 4; /* full: a new key needs a removed store's place */
    CHECK(app_kv_set("clock", "b", "2", 1) == HOST_OK);
    char value[4];
    CHECK(app_kv_get("gone", "a", value, sizeof value) == HOST_ERR_NOT_FOUND);
    CHECK(app_kv_get("timer", "a", value, sizeof value) == 1);
    CHECK(app_kv_get("sys.settings", "a", value, sizeof value) == 1);
    /* Nothing more to give up: the write is refused as no space, the stores stay. */
    CHECK(app_kv_set("clock", "c", "3", 1) == HOST_ERR_NO_SPACE);
    CHECK(app_kv_get("clock", "a", value, sizeof value) == 1 && app_kv_get("timer", "a", value, 4) == 1);
    nvs_fake_faults.capacity = 0;
    uninstall("clock");
    uninstall("timer");
}

static void test_a_failed_read_is_not_an_empty_store(void)
{
    fresh();
    CHECK(app_kv_set("clock", "zone", "UTC0", 4) == HOST_OK);
    nvs_fake_faults.open = ESP_FAIL;
    char value[8];
    CHECK(app_kv_get("clock", "zone", value, sizeof value) == HOST_ERR_FAILED);
    CHECK(app_kv_set("clock", "zone", "UTC1", 4) == HOST_ERR_FAILED);
    nvs_fake_faults.open = ESP_OK;
    nvs_fake_faults.commit = ESP_FAIL;
    CHECK(app_kv_set("clock", "zone", "UTC1", 4) == HOST_ERR_FAILED);
    nvs_fake_faults.commit = ESP_OK;
}

static void test_host_records_of_an_application(void)
{
    fresh();
    CHECK(app_kv_poll_pace("clock", 0) == 0);
    CHECK(app_kv_set_poll_pace("clock", 1, 300));
    CHECK(app_kv_poll_pace("clock", 1) == 300 && app_kv_poll_pace("clock", 0) == 0);
    CHECK(!app_kv_set_poll_pace("clock", SETTINGS_APP_POLLS, 60));
    CHECK(!app_kv_set_poll_pace("clock", -1, 60));
    CHECK(app_kv_poll_pace("clock", SETTINGS_APP_POLLS) == 0);
    uint32_t id = 9;
    CHECK(app_kv_run_id("clock", &id) && id == 0);
    CHECK(app_kv_set_run_id("clock", 77));
    CHECK(app_kv_run_id("clock", &id) && id == 77);
    CHECK(app_kv_poll_pace("clock", 1) == 300); /* one record holds both */
    /* Removal with its store: the records go, installed again it is new. */
    CHECK(app_kv_set("clock", "zone", "UTC0", 4) == HOST_OK);
    app_kv_erase("clock");
    char value[8];
    CHECK(app_kv_get("clock", "zone", value, sizeof value) == HOST_ERR_NOT_FOUND);
    CHECK(app_kv_run_id("clock", &id) && id == 0 && app_kv_poll_pace("clock", 1) == 0);
    /* Removal without the store keeps the values and drops only the records. */
    CHECK(app_kv_set("clock", "zone", "UTC0", 4) == HOST_OK);
    CHECK(app_kv_set_run_id("clock", 5));
    app_kv_remove_host_record("clock");
    CHECK(app_kv_get("clock", "zone", value, sizeof value) == 4);
    CHECK(app_kv_run_id("clock", &id) && id == 0);
    CHECK(nvs_fake_open_handles() == 0);
}

static void test_start_erases_an_unreadable_partition_once(void)
{
    nvs_fake_reset();
    nvs_fake_put_blob(PARTITION, NAMESPACE_PREFIX "clock", "zone", "UTC0", 4);
    nvs_fake_faults.init = ESP_ERR_NVS_NEW_VERSION_FOUND;
    app_kv_start();
    char value[8];
    CHECK(app_kv_get("clock", "zone", value, sizeof value) == HOST_ERR_NOT_FOUND);
    CHECK(app_kv_set("clock", "zone", "UTC0", 4) == HOST_OK);
}

int main(void)
{
    strcpy(test_dir, "/tmp/perink-kv-XXXXXX");
    CHECK(mkdtemp(test_dir) != NULL && chdir(test_dir) == 0 && mkdir(STORAGE_APPS_ROOT, 0700) == 0);
    test_values();
    test_the_promised_total();
    test_settings_and_defaults();
    test_a_full_partition_gives_up_removed_stores_first();
    test_a_failed_read_is_not_an_empty_store();
    test_host_records_of_an_application();
    test_start_erases_an_unreadable_partition_once();
    rmdir(STORAGE_APPS_ROOT);
    rmdir(test_dir);
    REPORT();
}
