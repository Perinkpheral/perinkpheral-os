/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include <stdbool.h>
#include <stdlib.h>
#include "nvs.h"
#include "tinytest.h"
#include "../../main/settings.h"
#include "app_store.h"

/* One store, "a.clock" in the appkv partition, with two keys. */
typedef enum {
    FAIL_NONE,
    FAIL_GET,
    FAIL_FIND,
    FAIL_NEXT,
    FAIL_INFO,
    FAIL_CENSUS_MISSING,
} failure_t;
static failure_t   failure;
static int         durable[2], pending[2];
static int         open_handles, iterators, censuses;
static const char *keys[] = { "first", "second" };
struct nvs_opaque_iterator_t {
    int key;
};

esp_err_t nvs_open_from_partition(const char *partition, const char *name, nvs_open_mode_t mode,
                                  nvs_handle_t *handle)
{
    (void)mode;
    CHECK_STR(partition, "appkv");
    CHECK_STR(name, "a.clock");
    *handle = 1;
    memcpy(pending, durable, sizeof pending);
    open_handles++;
    return ESP_OK;
}

void nvs_close(nvs_handle_t handle)
{
    (void)handle;
    open_handles--;
}

static int key_index(const char *key)
{
    return strcmp(key, keys[0]) == 0 ? 0 : 1;
}

esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key, void *value, size_t *length)
{
    (void)handle;
    int index = key_index(key);
    if (index == 1 && failure == FAIL_CENSUS_MISSING) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (failure == FAIL_GET) {
        return ESP_FAIL;
    }
    if (pending[index] == 0) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (value != NULL) {
        CHECK(*length >= sizeof(int));
        memcpy(value, &pending[index], sizeof(int));
    }
    *length = sizeof(int);
    return ESP_OK;
}

esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *value, size_t length)
{
    (void)handle;
    CHECK(length == sizeof(int));
    memcpy(&pending[key_index(key)], value, length);
    return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t handle)
{
    (void)handle;
    memcpy(durable, pending, sizeof durable);
    return ESP_OK;
}

esp_err_t nvs_erase_all(nvs_handle_t handle)
{
    (void)handle;
    memset(pending, 0, sizeof pending);
    return ESP_OK;
}

esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key)
{
    (void)handle;
    pending[key_index(key)] = 0;
    return ESP_OK;
}

esp_err_t nvs_entry_find(const char *partition, const char *name, nvs_type_t type, nvs_iterator_t *entry)
{
    (void)type;
    CHECK_STR(partition, "appkv");
    censuses++;
    if (name != NULL && failure == FAIL_FIND) {
        return ESP_FAIL;
    }
    if (durable[0] == 0 && durable[1] == 0) {
        *entry = NULL;
        return ESP_ERR_NVS_NOT_FOUND;
    }
    *entry = malloc(sizeof **entry);
    **entry = (struct nvs_opaque_iterator_t){ durable[0] == 0 ? 1 : 0 };
    iterators++;
    return ESP_OK;
}

esp_err_t nvs_entry_next(nvs_iterator_t *entry)
{
    if (failure == FAIL_NEXT || ++(*entry)->key == 2 || durable[(*entry)->key] == 0) {
        nvs_release_iterator(*entry);
        *entry = NULL;
        return failure == FAIL_NEXT ? ESP_FAIL : ESP_ERR_NVS_NOT_FOUND;
    }
    return ESP_OK;
}

esp_err_t nvs_entry_info(nvs_iterator_t entry, nvs_entry_info_t *info)
{
    if (failure == FAIL_INFO) {
        return ESP_FAIL;
    }
    strcpy(info->namespace_name, "a.clock");
    strcpy(info->key, keys[entry->key]);
    return ESP_OK;
}

void nvs_release_iterator(nvs_iterator_t entry)
{
    if (entry != NULL) {
        iterators--;
        free(entry);
    }
}

esp_err_t nvs_get_stats(const char *partition, nvs_stats_t *stats)
{
    (void)partition;
    stats->free_entries = 10;
    return ESP_OK;
}
esp_err_t nvs_flash_init_partition(const char *partition)
{
    (void)partition;
    return ESP_OK;
}
esp_err_t nvs_flash_erase_partition(const char *partition)
{
    (void)partition;
    return ESP_OK;
}
static bool                  record_read_ok = true, record_write_ok = true;
static settings_app_record_t saved_record;
bool                         settings_load_app_record(const char *name, settings_app_record_t *record)
{
    (void)name;
    *record = saved_record;
    return record_read_ok;
}
bool settings_save_app_record(const char *name, const settings_app_record_t *record)
{
    (void)name;
    if (record_write_ok) {
        saved_record = *record;
    }
    return record_write_ok;
}
void settings_remove_app_record(const char *name)
{
    (void)name;
}
char *app_store_read_manifest(const char *root, const char *name)
{
    (void)root;
    (void)name;
    return NULL;
}

#include "../../main/app_kv.c"

int main(void)
{
    /* A value is written, read back and erased with its store. */
    memset(durable, 0, sizeof durable);
    int value = 44;
    CHECK(app_kv_set("clock", "first", &value, sizeof value) == HOST_OK);
    CHECK(durable[0] == 44);
    app_kv_erase("clock");
    CHECK(durable[0] == 0 && durable[1] == 0);
    CHECK(open_handles == 0 && iterators == 0);
    /* A value that replaces one no larger needs no census of the partition; a new one does. */
    memset(durable, 0, sizeof durable);
    durable[1] = 22;
    censuses = 0;
    CHECK(app_kv_set("clock", "first", &value, sizeof value) == HOST_OK && censuses == 1);
    value = 45;
    CHECK(app_kv_set("clock", "first", &value, sizeof value) == HOST_OK && censuses == 1);
    CHECK(durable[0] == 45 && durable[1] == 22);
    CHECK(app_kv_set("clock", "first", NULL, 0) == HOST_OK && censuses == 1 && durable[0] == 0);
    CHECK(open_handles == 0 && iterators == 0);
    /* Quota enumeration and size failures must not permit any mutation: a new value is counted
     * against what the others keep. */
    const failure_t census_failures[] = { FAIL_FIND, FAIL_NEXT, FAIL_INFO, FAIL_GET, FAIL_CENSUS_MISSING };
    for (size_t index = 0; index < sizeof census_failures / sizeof census_failures[0]; index++) {
        memset(durable, 0, sizeof durable);
        durable[1] = 22;
        failure = census_failures[index];
        nvs_handle_t store;
        CHECK(open_store("clock", NVS_READWRITE, &store) == ESP_OK);
        size_t bytes = 99;
        CHECK(stored_bytes(store, "clock", "first", &bytes) == ESP_FAIL && bytes == 99);
        nvs_close(store);
        int replacement = 33;
        CHECK(app_kv_set("clock", "first", &replacement, sizeof replacement) == HOST_ERR_FAILED);
        CHECK(durable[0] == 0 && durable[1] == 22);
        CHECK(open_handles == 0 && iterators == 0);
    }
    failure = FAIL_NONE;
    uint32_t seen = 99;
    record_read_ok = false;
    CHECK(!app_kv_run_id("clock", &seen) && seen == 99);
    CHECK(!app_kv_set_run_id("clock", 2));
    CHECK(!app_kv_set_poll_pace("clock", 0, 60));
    record_read_ok = true;
    record_write_ok = false;
    CHECK(app_kv_run_id("clock", &seen) && seen == 0);
    CHECK(!app_kv_set_run_id("clock", 2));
    CHECK(saved_record.seen == 0);
    record_write_ok = true;
    CHECK(app_kv_set_run_id("clock", 2));
    CHECK(app_kv_run_id("clock", &seen) && seen == 2);
    REPORT();
}
