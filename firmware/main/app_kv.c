/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "app_kv.h"
#include "app_space.h"
#include "settings.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/stat.h>

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "app_store.h"
#include "storage.h"

#include "app_manifest.h"
#include "host_api.h"

static const char *TAG = "app_kv";

#define PARTITION        "appkv"
#define NAMESPACE_PREFIX "a."
#define SYSTEM_PREFIX    NAMESPACE_PREFIX "sys."

_Static_assert(sizeof NAMESPACE_PREFIX - 1 + APP_NAME_MAX <= NVS_NS_NAME_MAX_SIZE - 1,
               "an application's namespace has to fit NVS");
_Static_assert(HOST_KV_KEY_MAX <= NVS_KEY_NAME_MAX_SIZE - 1, "a key has to fit NVS");

static int32_t storage_failed(const char *app_name, const char *key, esp_err_t err)
{
    ESP_LOGW(TAG, "%s: \"%s\": %s", app_name, key, esp_err_to_name(err));
    return HOST_ERR_FAILED;
}

static esp_err_t open_store(const char *app_name, nvs_open_mode_t mode, nvs_handle_t *store)
{
    char namespace[NVS_NS_NAME_MAX_SIZE];
    snprintf(namespace, sizeof namespace, NAMESPACE_PREFIX "%s", app_name);
    return nvs_open_from_partition(PARTITION, namespace, mode, store);
}

static bool erase_namespace(const char *namespace)
{
    nvs_handle_t store;
    if (nvs_open_from_partition(PARTITION, namespace, NVS_READWRITE, &store) != ESP_OK) {
        return false;
    }
    bool erased = nvs_erase_all(store) == ESP_OK && nvs_commit(store) == ESP_OK;
    nvs_close(store);
    return erased;
}

/* Namespace of the first value in the partition for which `is_wanted` returns true. */
static bool find_namespace(bool (*is_wanted)(const char *namespace), char found[NVS_NS_NAME_MAX_SIZE])
{
    bool           is_found = false;
    char           asked[NVS_NS_NAME_MAX_SIZE] = "";
    nvs_iterator_t entry = NULL;
    esp_err_t      err = nvs_entry_find(PARTITION, NULL, NVS_TYPE_BLOB, &entry);
    while (err == ESP_OK && !is_found) {
        nvs_entry_info_t info;
        nvs_entry_info(entry, &info);
        /* A namespace's values mostly follow one another: its answer is the same for each. */
        bool is_asked = strcmp(asked, info.namespace_name) == 0;
        strlcpy(asked, info.namespace_name, sizeof asked);
        if (!is_asked && is_wanted(info.namespace_name)) {
            strlcpy(found, info.namespace_name, NVS_NS_NAME_MAX_SIZE);
            is_found = true;
        }
        err = nvs_entry_next(&entry);
    }
    nvs_release_iterator(entry);
    return is_found;
}

static bool is_app_namespace(const char *namespace)
{
    return strncmp(namespace, NAMESPACE_PREFIX, sizeof NAMESPACE_PREFIX - 1) == 0;
}

/* A store left by an application that is not on the device. */
static bool is_orphaned(const char *namespace)
{
    if (!is_app_namespace(namespace) || strncmp(namespace, SYSTEM_PREFIX, sizeof SYSTEM_PREFIX - 1) == 0) {
        return false;
    }
    /* A storage that cannot be read says nothing about who is installed. */
    struct stat root;
    if (stat(STORAGE_APPS_ROOT, &root) != 0) {
        return false;
    }
    char folder[sizeof STORAGE_APPS_ROOT + NVS_NS_NAME_MAX_SIZE];
    snprintf(folder, sizeof folder, STORAGE_APPS_ROOT "/%s", namespace + sizeof NAMESPACE_PREFIX - 1);
    struct stat entry;
    return stat(folder, &entry) != 0 && errno == ENOENT;
}

int app_kv_orphaned(char names[][APP_NAME_MAX + 1], int capacity)
{
    int            count = 0;
    char           asked[NVS_NS_NAME_MAX_SIZE] = "";
    nvs_iterator_t entry = NULL;
    esp_err_t      err = nvs_entry_find(PARTITION, NULL, NVS_TYPE_BLOB, &entry);
    while (err == ESP_OK && count < capacity) {
        nvs_entry_info_t info;
        nvs_entry_info(entry, &info);
        const char *name = info.namespace_name + sizeof NAMESPACE_PREFIX - 1;
        /* Each value would stat the application's folder again: a namespace is asked once while
         * its values follow one another, and a name already listed is not asked. */
        bool is_new = strcmp(asked, info.namespace_name) != 0 && strlen(name) <= APP_NAME_MAX;
        strlcpy(asked, info.namespace_name, sizeof asked);
        for (int i = 0; i < count && is_new; i++) {
            is_new = strcmp(names[i], name) != 0;
        }
        is_new = is_new && is_orphaned(info.namespace_name);
        if (is_new) {
            strlcpy(names[count++], name, APP_NAME_MAX + 1);
        }
        err = nvs_entry_next(&entry);
    }
    nvs_release_iterator(entry);
    return count;
}

void app_kv_start(void)
{
    esp_err_t err = nvs_flash_init_partition(PARTITION);
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "%s, erasing once", esp_err_to_name(err));
        nvs_flash_erase_partition(PARTITION);
        err = nvs_flash_init_partition(PARTITION);
    }
    if (err != ESP_OK) {
        /* The device runs without: every kv call fails. */
        ESP_LOGE(TAG, "the stores cannot be opened: %s", esp_err_to_name(err));
        return;
    }
}

void app_kv_erase_all(void)
{
    nvs_flash_erase_partition(PARTITION);
}

int app_kv_setting_state(void *context, const char *key)
{
    char    value[2];
    int32_t length = app_kv_get(context, key, value, 1);
    if (length == HOST_ERR_NOT_FOUND) {
        return APP_SETTING_NOT_STORED;
    }
    if (length == 0) {
        return APP_SETTING_STORED_EMPTY;
    }
    return length > 0 || length == HOST_ERR_NO_SPACE ? APP_SETTING_STORED : APP_SETTING_UNKNOWN;
}

int32_t app_kv_get_or_default(const char *app_name, const char *key, void *value, int32_t capacity)
{
    int32_t result = app_kv_get(app_name, key, value, capacity);
    if (result != HOST_ERR_NOT_FOUND) {
        return result;
    }
    /* A system application has no manifest of settings on the disk. */
    char *manifest = app_store_read_manifest(STORAGE_APPS_ROOT, app_name);
    if (manifest == NULL) {
        return result;
    }
    char preset[APP_SETTING_VALUE_MAX + 1];
    int  length = app_manifest_setting_default(manifest, key, preset, sizeof preset);
    free(manifest);
    if (length < 0) {
        return result;
    }
    if (length > capacity) {
        return HOST_ERR_NO_SPACE;
    }
    memcpy(value, preset, (size_t)length);
    return length;
}

int32_t app_kv_get(const char *app_name, const char *key, void *value, int32_t capacity)
{
    nvs_handle_t store;
    esp_err_t    err = open_store(app_name, NVS_READONLY, &store);
    if (err != ESP_OK) {
        /* A namespace with no writes does not exist. Any other error is a storage failure,
         * reported as such so that an application does not take it for an empty store and
         * overwrite its state. */
        return err == ESP_ERR_NVS_NOT_FOUND ? HOST_ERR_NOT_FOUND : storage_failed(app_name, key, err);
    }
    size_t stored_length = 0;
    err = nvs_get_blob(store, key, NULL, &stored_length);
    int32_t result;
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        result = HOST_ERR_NOT_FOUND;
    } else if (err != ESP_OK) {
        result = storage_failed(app_name, key, err);
    } else if (stored_length > (size_t)capacity) {
        result = HOST_ERR_NO_SPACE;
    } else {
        err = nvs_get_blob(store, key, value, &stored_length);
        result = err == ESP_OK ? (int32_t)stored_length : storage_failed(app_name, key, err);
    }
    nvs_close(store);
    return result;
}

/* Bytes the application keeps in the storage, the value under `except_key` left out. */
static esp_err_t stored_bytes(nvs_handle_t store, const char *app_name, const char *except_key, size_t *bytes)
{
    char namespace[NVS_NS_NAME_MAX_SIZE];
    snprintf(namespace, sizeof namespace, NAMESPACE_PREFIX "%s", app_name);
    size_t         total = 0;
    nvs_iterator_t entry = NULL;
    esp_err_t      err = nvs_entry_find(PARTITION, namespace, NVS_TYPE_BLOB, &entry);
    bool           complete = err == ESP_ERR_NVS_NOT_FOUND;
    while (err == ESP_OK) {
        nvs_entry_info_t info;
        err = nvs_entry_info(entry, &info);
        if (err != ESP_OK) {
            break;
        }
        size_t length = 0;
        if (strcmp(info.key, except_key) != 0) {
            err = nvs_get_blob(store, info.key, NULL, &length);
            if (err != ESP_OK) {
                break;
            }
            if (length > HOST_KV_TOTAL_MAX || app_space_kv_bytes(length) > HOST_KV_TOTAL_MAX ||
                total > HOST_KV_TOTAL_MAX - app_space_kv_bytes(length)) {
                err = ESP_FAIL;
                break;
            }
            total += app_space_kv_bytes(length);
        }
        err = nvs_entry_next(&entry);
        complete = err == ESP_ERR_NVS_NOT_FOUND;
    }
    nvs_release_iterator(entry);
    if (!complete) {
        /* A value disappearing during a census is a failed read, not its end. */
        return err == ESP_ERR_NVS_NOT_FOUND ? ESP_FAIL : err;
    }
    *bytes = total;
    return ESP_OK;
}

static bool is_full(esp_err_t err)
{
    return err == ESP_ERR_NVS_NOT_ENOUGH_SPACE || err == ESP_ERR_NVS_NO_FREE_PAGES;
}

/* Returns HOST_OK, HOST_ERR_NO_SPACE for a value over what the application may keep,
 * or the storage's own error in *storage_error. */
static int32_t write_value(const char *app_name, const char *key, const void *value, int32_t value_length,
                           bool keep_empty, esp_err_t *storage_error)
{
    *storage_error = ESP_OK;
    nvs_handle_t store;
    esp_err_t    err = open_store(app_name, NVS_READWRITE, &store);
    if (err != ESP_OK) {
        *storage_error = err;
        return HOST_ERR_FAILED;
    }
    bool keeps = value_length > 0 || keep_empty;
    /* Every value an application keeps passed the check below, so what it keeps is within its
     * limit, and a value no larger than the one it replaces keeps it there. The census reads
     * every entry of the partition from flash: it is left for a value that is new or grows. */
    size_t replaced = 0;
    bool   grows = keeps && (nvs_get_blob(store, key, NULL, &replaced) != ESP_OK ||
                             app_space_kv_bytes((size_t)value_length) > app_space_kv_bytes(replaced));
    if (grows) {
        size_t used = 0;
        err = stored_bytes(store, app_name, key, &used);
        if (err != ESP_OK) {
            nvs_close(store);
            *storage_error = err;
            return HOST_ERR_FAILED;
        }
        if (used + app_space_kv_bytes((size_t)value_length) > HOST_KV_TOTAL_MAX) {
            nvs_close(store);
            ESP_LOGW(TAG, "%s: \"%s\" is over what an application may keep", app_name, key);
            return HOST_ERR_NO_SPACE;
        }
    }
    err = keeps ? nvs_set_blob(store, key, value, (size_t)value_length) : nvs_erase_key(store, key);
    if (err == ESP_ERR_NVS_NOT_FOUND && value_length == 0) {
        err = ESP_OK; /* removing what is not there is done already */
    }
    if (err == ESP_OK) {
        err = nvs_commit(store);
    }
    nvs_close(store);
    *storage_error = err;
    return err == ESP_OK ? HOST_OK : HOST_ERR_FAILED;
}

static int32_t store_value(const char *app_name, const char *key, const void *value, int32_t value_length,
                           bool keep_empty)
{
    esp_err_t err;
    int32_t   result = write_value(app_name, key, value, value_length, keep_empty, &err);
    /* Full: what removed applications left behind goes first, one at a time, as long as
     * that helps. */
    char orphaned[NVS_NS_NAME_MAX_SIZE];
    while (is_full(err) && find_namespace(is_orphaned, orphaned)) {
        ESP_LOGW(TAG, "full: forgetting what %s kept", orphaned + sizeof NAMESPACE_PREFIX - 1);
        if (!erase_namespace(orphaned)) {
            break;
        }
        result = write_value(app_name, key, value, value_length, keep_empty, &err);
    }
    if (is_full(err)) {
        ESP_LOGW(TAG, "%s: no room for \"%s\"", app_name, key);
        return HOST_ERR_NO_SPACE;
    }
    return err == ESP_OK ? result : storage_failed(app_name, key, err);
}

int32_t app_kv_set(const char *app_name, const char *key, const void *value, int32_t value_length)
{
    return store_value(app_name, key, value, value_length, false);
}

int32_t app_kv_set_setting(const char *app_name, const char *key, const char *value)
{
    /* A user's empty setting overrides a default. It is an empty blob, distinct from an
     * absent key; the ABI's kv_set(..., 0) still deletes. */
    return store_value(app_name, key, value, (int32_t)strlen(value), true);
}

/* The host's own records for an application (poll paces, last run version) are
 * settings.c's, so the applications' partition is theirs to the last byte promised. */
_Static_assert(SETTINGS_APP_POLLS == APP_POLLS_MAX, "a pace for every poll");

uint32_t app_kv_poll_pace(const char *app_name, int poll)
{
    settings_app_record_t record;
    settings_load_app_record(app_name, &record);
    return poll >= 0 && poll < SETTINGS_APP_POLLS ? record.pace[poll] : 0;
}

bool app_kv_set_poll_pace(const char *app_name, int poll, uint32_t every_s)
{
    if (poll < 0 || poll >= SETTINGS_APP_POLLS) {
        return false;
    }
    settings_app_record_t record;
    if (!settings_load_app_record(app_name, &record)) {
        return false;
    }
    record.pace[poll] = every_s;
    return settings_save_app_record(app_name, &record);
}

bool app_kv_run_id(const char *app_name, uint32_t *id)
{
    settings_app_record_t record;
    if (!settings_load_app_record(app_name, &record)) {
        return false;
    }
    *id = record.seen;
    return true;
}

bool app_kv_set_run_id(const char *app_name, uint32_t id)
{
    settings_app_record_t record;
    if (!settings_load_app_record(app_name, &record)) {
        return false;
    }
    record.seen = id;
    return settings_save_app_record(app_name, &record);
}

void app_kv_remove_host_record(const char *app_name)
{
    settings_remove_app_record(app_name);
}

void app_kv_erase(const char *app_name)
{
    settings_remove_app_record(app_name);

    nvs_handle_t store;
    if (open_store(app_name, NVS_READWRITE, &store) != ESP_OK) {
        return;
    }
    esp_err_t err = nvs_erase_all(store);
    if (err == ESP_OK) {
        err = nvs_commit(store);
    }
    nvs_close(store);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s: the store could not be emptied: %s", app_name, esp_err_to_name(err));
    }
}

size_t app_kv_free_bytes(void)
{
    nvs_stats_t stats;
    if (nvs_get_stats(PARTITION, &stats) != ESP_OK) {
        return 0;
    }
    return stats.free_entries * APP_SPACE_KV_ENTRY_BYTES;
}
