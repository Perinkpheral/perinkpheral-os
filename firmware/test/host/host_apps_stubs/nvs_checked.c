/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * Keep the shared NVS backend and faults. The operations used by the run-ID
 * store also enforce ESP-IDF's argument, access mode and handle preconditions.
 */
#define nvs_open_from_partition backend_open_partition
#define nvs_open                backend_open
#define nvs_get_blob            backend_get_blob
#define nvs_set_blob            backend_set_blob
#define nvs_erase_key           backend_erase_key
#define nvs_commit              backend_commit
#define nvs_close               backend_close
#define nvs_fake_reset          backend_reset
#include "../nvs_fake/nvs_fake.c"
#undef nvs_open_from_partition
#undef nvs_open
#undef nvs_get_blob
#undef nvs_set_blob
#undef nvs_erase_key
#undef nvs_commit
#undef nvs_close
#undef nvs_fake_reset

#include <assert.h>
#include "nvs_checked.h"

esp_err_t host_apps_erase_failure;

/* The backend's handles own a namespace and mode until closed. */
static bool valid_handle(nvs_handle_t handle)
{
    return handle > 0 && handle <= HANDLES_MAX && s_handles[handle - 1].used;
}

static bool valid_key(const char *key)
{
    return key != NULL && key[0] != '\0' && strlen(key) < NVS_KEY_NAME_MAX_SIZE;
}

esp_err_t nvs_open_from_partition(const char *partition, const char *name, nvs_open_mode_t mode,
                                  nvs_handle_t *handle)
{
    if (partition == NULL || partition[0] == '\0' || strlen(partition) >= sizeof s_handles[0].partition ||
        name == NULL || name[0] == '\0' || strlen(name) >= NVS_NS_NAME_MAX_SIZE || handle == NULL ||
        (mode != NVS_READONLY && mode != NVS_READWRITE)) {
        return ESP_ERR_INVALID_ARG;
    }
    return backend_open_partition(partition, name, mode, handle);
}

esp_err_t nvs_open(const char *name, nvs_open_mode_t mode, nvs_handle_t *handle)
{
    return nvs_open_from_partition(NVS_DEFAULT_PART_NAME, name, mode, handle);
}

esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key, void *value, size_t *length)
{
    if (!valid_handle(handle) || !valid_key(key) || length == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return backend_get_blob(handle, key, value, length);
}

esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *value, size_t length)
{
    if (!valid_handle(handle) || !valid_key(key) || (value == NULL && length != 0)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_handles[handle - 1].mode != NVS_READWRITE) {
        return ESP_FAIL;
    }
    return backend_set_blob(handle, key, value, length);
}

esp_err_t nvs_commit(nvs_handle_t handle)
{
    if (!valid_handle(handle)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_handles[handle - 1].mode != NVS_READWRITE) {
        return ESP_FAIL;
    }
    /* ESP-IDF 5.5.5 nvs_handle_simple.cpp, NVSHandleSimple::commit:
     * a valid writable handle returns ESP_OK; writes report storage failures. */
    assert(nvs_fake_faults.commit == ESP_OK);
    return backend_commit(handle);
}

esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key)
{
    /* ESP-IDF NVSHandleSimple::erase_item rejects read-only handles and
     * propagates storage errors before the record can be removed. */
    if (!valid_handle(handle)) {
        return ESP_ERR_NVS_INVALID_HANDLE;
    }
    assert(valid_key(key));
    if (s_handles[handle - 1].mode != NVS_READWRITE) {
        return ESP_ERR_NVS_READ_ONLY;
    }
    if (host_apps_erase_failure != ESP_OK) {
        return host_apps_erase_failure;
    }
    return backend_erase_key(handle, key);
}

void nvs_close(nvs_handle_t handle)
{
    assert(valid_handle(handle));
    backend_close(handle);
}

void nvs_fake_reset(void)
{
    assert(nvs_fake_open_handles() == 0);
    backend_reset();
    host_apps_erase_failure = ESP_OK;
}
