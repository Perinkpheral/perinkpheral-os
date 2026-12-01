/* SPDX-License-Identifier: MIT */
/* Keep the shared NVS storage and fault injection; validate the API used here. */
#define nvs_open_from_partition backend_open_partition
#define nvs_open                backend_open
#define nvs_get_u32             backend_get_u32
#define nvs_set_u32             backend_set_u32
#define nvs_commit              backend_commit
#define nvs_close               backend_close
#define nvs_fake_reset          backend_reset
#include "../nvs_fake/nvs_fake.c"
#undef nvs_open_from_partition
#undef nvs_open
#undef nvs_get_u32
#undef nvs_set_u32
#undef nvs_commit
#undef nvs_close
#undef nvs_fake_reset

#include <assert.h>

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

esp_err_t nvs_get_u32(nvs_handle_t handle, const char *key, uint32_t *value)
{
    if (!valid_handle(handle) || !valid_key(key) || value == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return backend_get_u32(handle, key, value);
}

esp_err_t nvs_set_u32(nvs_handle_t handle, const char *key, uint32_t value)
{
    if (!valid_handle(handle) || !valid_key(key)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_handles[handle - 1].mode != NVS_READWRITE) {
        return ESP_FAIL;
    }
    return backend_set_u32(handle, key, value);
}

esp_err_t nvs_commit(nvs_handle_t handle)
{
    if (!valid_handle(handle)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_handles[handle - 1].mode != NVS_READWRITE) {
        return ESP_FAIL;
    }
    /* ESP-IDF 5.5.5 NVSHandleSimple::commit succeeds for a valid RW handle. */
    assert(nvs_fake_faults.commit == ESP_OK);
    return backend_commit(handle);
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
}
