/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * ESP-IDF's NVS served from memory for host tests (nvs_fake.h).
 */
#include "nvs_fake.h"

#include <stdlib.h>
#include <string.h>

#include "nvs_flash.h"

#define ENTRIES_MAX 256
#define VALUE_MAX   4096
#define HANDLES_MAX 16

typedef struct {
    bool          used;
    char          partition[16];
    char          namespace_name[NVS_NS_NAME_MAX_SIZE];
    char          key[NVS_KEY_NAME_MAX_SIZE];
    nvs_type_t    type;
    size_t        length;
    unsigned char value[VALUE_MAX];
} entry_t;

typedef struct {
    bool            used;
    char            partition[16];
    char            namespace_name[NVS_NS_NAME_MAX_SIZE];
    nvs_open_mode_t mode;
} handle_t;

struct nvs_opaque_iterator_t {
    char       partition[16];
    char       namespace_name[NVS_NS_NAME_MAX_SIZE];
    bool       any_namespace;
    nvs_type_t type;
    int        at;
};

nvs_fake_faults_t nvs_fake_faults;
static entry_t    s_entries[ENTRIES_MAX];
static handle_t   s_handles[HANDLES_MAX];
static int        s_writes, s_commits, s_sets;
static bool       s_erased;
static int        s_iterator_failures;

void nvs_fake_reset(void)
{
    memset(s_entries, 0, sizeof s_entries);
    memset(s_handles, 0, sizeof s_handles);
    nvs_fake_faults = (nvs_fake_faults_t){ .sets_before_full = -1 };
    s_writes = s_commits = s_sets = 0;
    s_erased = false;
    s_iterator_failures = 0;
}

int nvs_fake_iterator_failures(void)
{
    return s_iterator_failures;
}

int nvs_fake_writes(void)
{
    return s_writes;
}

int nvs_fake_commits(void)
{
    return s_commits;
}

int nvs_fake_open_handles(void)
{
    int open = 0;
    for (int i = 0; i < HANDLES_MAX; i++) {
        open += s_handles[i].used;
    }
    return open;
}

static entry_t *find(const char *partition, const char *namespace_name, const char *key)
{
    for (int i = 0; i < ENTRIES_MAX; i++) {
        entry_t *entry = &s_entries[i];
        if (entry->used && strcmp(entry->partition, partition) == 0 &&
            strcmp(entry->namespace_name, namespace_name) == 0 && strcmp(entry->key, key) == 0) {
            return entry;
        }
    }
    return NULL;
}

static bool namespace_exists(const char *partition, const char *namespace_name)
{
    for (int i = 0; i < ENTRIES_MAX; i++) {
        if (s_entries[i].used && strcmp(s_entries[i].partition, partition) == 0 &&
            strcmp(s_entries[i].namespace_name, namespace_name) == 0) {
            return true;
        }
    }
    return false;
}

static esp_err_t put(const char *partition, const char *namespace_name, const char *key, nvs_type_t type,
                     const void *value, size_t length)
{
    if (strlen(key) >= NVS_KEY_NAME_MAX_SIZE || length > VALUE_MAX) {
        return ESP_ERR_NVS_INVALID_LENGTH;
    }
    entry_t *entry = find(partition, namespace_name, key);
    for (int i = 0; entry == NULL && i < ENTRIES_MAX; i++) {
        if (!s_entries[i].used) {
            entry = &s_entries[i];
        }
    }
    int used = 0;
    for (int i = 0; i < ENTRIES_MAX; i++) {
        used += s_entries[i].used && strcmp(s_entries[i].partition, partition) == 0;
    }
    if (entry == NULL || (!entry->used && nvs_fake_faults.capacity > 0 && used >= nvs_fake_faults.capacity)) {
        return ESP_ERR_NVS_NOT_ENOUGH_SPACE;
    }
    *entry = (entry_t){ .used = true, .type = type, .length = length };
    strcpy(entry->partition, partition);
    strcpy(entry->namespace_name, namespace_name);
    strcpy(entry->key, key);
    memcpy(entry->value, value, length);
    return ESP_OK;
}

void nvs_fake_put_u8(const char *partition, const char *namespace_name, const char *key, uint8_t value)
{
    put(partition, namespace_name, key, NVS_TYPE_U8, &value, sizeof value);
}

void nvs_fake_put_blob(const char *partition, const char *namespace_name, const char *key, const void *value,
                       size_t length)
{
    put(partition, namespace_name, key, NVS_TYPE_BLOB, value, length);
}

bool nvs_fake_has(const char *partition, const char *namespace_name, const char *key)
{
    return find(partition, namespace_name, key) != NULL;
}

/* ---- flash ---- */

esp_err_t nvs_flash_init_partition(const char *partition)
{
    (void)partition;
    return s_erased ? ESP_OK : nvs_fake_faults.init;
}

esp_err_t nvs_flash_init(void)
{
    return nvs_flash_init_partition(NVS_DEFAULT_PART_NAME);
}

esp_err_t nvs_flash_erase_partition(const char *partition)
{
    for (int i = 0; i < ENTRIES_MAX; i++) {
        if (s_entries[i].used && strcmp(s_entries[i].partition, partition) == 0) {
            s_entries[i].used = false;
        }
    }
    s_erased = true;
    return ESP_OK;
}

esp_err_t nvs_flash_erase(void)
{
    return nvs_flash_erase_partition(NVS_DEFAULT_PART_NAME);
}

/* ---- handles ---- */

esp_err_t nvs_open_from_partition(const char *partition, const char *name, nvs_open_mode_t mode,
                                  nvs_handle_t *handle)
{
    if (nvs_fake_faults.open != ESP_OK) {
        return nvs_fake_faults.open;
    }
    if (strlen(name) >= NVS_NS_NAME_MAX_SIZE) {
        return ESP_ERR_INVALID_ARG;
    }
    /* As ESP-IDF: a namespace that holds nothing does not exist for a reader. */
    if (mode == NVS_READONLY && !namespace_exists(partition, name)) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    for (int i = 0; i < HANDLES_MAX; i++) {
        if (!s_handles[i].used) {
            s_handles[i] = (handle_t){ .used = true, .mode = mode };
            strcpy(s_handles[i].partition, partition);
            strcpy(s_handles[i].namespace_name, name);
            *handle = (nvs_handle_t)(i + 1);
            return ESP_OK;
        }
    }
    return ESP_ERR_NO_MEM;
}

esp_err_t nvs_open(const char *name, nvs_open_mode_t mode, nvs_handle_t *handle)
{
    return nvs_open_from_partition(NVS_DEFAULT_PART_NAME, name, mode, handle);
}

static handle_t *handle_of(nvs_handle_t handle)
{
    if (handle < 1 || handle > HANDLES_MAX || !s_handles[handle - 1].used) {
        abort(); /* a closed or unknown handle is the code's bug */
    }
    return &s_handles[handle - 1];
}

void nvs_close(nvs_handle_t handle)
{
    handle_of(handle)->used = false;
}

esp_err_t nvs_commit(nvs_handle_t handle)
{
    handle_of(handle);
    s_commits++;
    return nvs_fake_faults.commit;
}

/* ---- values ---- */

static esp_err_t set(nvs_handle_t handle, const char *key, nvs_type_t type, const void *value, size_t length)
{
    handle_t *open = handle_of(handle);
    if (open->mode != NVS_READWRITE) {
        return ESP_ERR_NVS_READ_ONLY;
    }
    if (nvs_fake_faults.sets_before_full >= 0 && s_sets >= nvs_fake_faults.sets_before_full) {
        return ESP_ERR_NVS_NOT_ENOUGH_SPACE;
    }
    esp_err_t result = put(open->partition, open->namespace_name, key, type, value, length);
    if (result == ESP_OK) {
        s_sets++;
        s_writes++;
    }
    return result;
}

static esp_err_t get(nvs_handle_t handle, const char *key, nvs_type_t type, entry_t **found)
{
    handle_t *open = handle_of(handle);
    entry_t  *entry = find(open->partition, open->namespace_name, key);
    if (entry == NULL) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (entry->type != type) {
        return ESP_ERR_NVS_TYPE_MISMATCH;
    }
    *found = entry;
    return ESP_OK;
}

esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *value, size_t length)
{
    return set(handle, key, NVS_TYPE_BLOB, value, length);
}

esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key, void *value, size_t *length)
{
    entry_t  *entry;
    esp_err_t result = get(handle, key, NVS_TYPE_BLOB, &entry);
    if (result != ESP_OK) {
        return result;
    }
    if (value == NULL) {
        *length = entry->length;
        return ESP_OK;
    }
    if (*length < entry->length) {
        return ESP_ERR_NVS_INVALID_LENGTH;
    }
    memcpy(value, entry->value, entry->length);
    *length = entry->length;
    return ESP_OK;
}

esp_err_t nvs_set_str(nvs_handle_t handle, const char *key, const char *value)
{
    return set(handle, key, NVS_TYPE_STR, value, strlen(value) + 1);
}

esp_err_t nvs_get_str(nvs_handle_t handle, const char *key, char *value, size_t *length)
{
    entry_t  *entry;
    esp_err_t result = get(handle, key, NVS_TYPE_STR, &entry);
    if (result != ESP_OK) {
        return result;
    }
    if (value == NULL) {
        *length = entry->length;
        return ESP_OK;
    }
    if (*length < entry->length) {
        return ESP_ERR_NVS_INVALID_LENGTH;
    }
    memcpy(value, entry->value, entry->length);
    if (nvs_fake_faults.corrupt_key != NULL && strcmp(key, nvs_fake_faults.corrupt_key) == 0) {
        memset(value, '#', entry->length - 1); /* the buffer is filled before the CRC fails */
        return ESP_FAIL;
    }
    *length = entry->length;
    return ESP_OK;
}

#define NUMBER(suffix, ctype, kind)                                                                          \
    esp_err_t nvs_set_##suffix(nvs_handle_t handle, const char *key, ctype value)                            \
    {                                                                                                        \
        return set(handle, key, kind, &value, sizeof value);                                                 \
    }                                                                                                        \
    esp_err_t nvs_get_##suffix(nvs_handle_t handle, const char *key, ctype *value)                           \
    {                                                                                                        \
        entry_t  *entry;                                                                                     \
        esp_err_t result = get(handle, key, kind, &entry);                                                   \
        if (result == ESP_OK) {                                                                              \
            memcpy(value, entry->value, sizeof *value);                                                      \
        }                                                                                                    \
        return result;                                                                                       \
    }
NUMBER(u8, uint8_t, NVS_TYPE_U8)
NUMBER(u16, uint16_t, NVS_TYPE_U16)
NUMBER(u32, uint32_t, NVS_TYPE_U32)

esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key)
{
    handle_t *open = handle_of(handle);
    if (open->mode != NVS_READWRITE) {
        return ESP_ERR_NVS_READ_ONLY;
    }
    if (nvs_fake_faults.erase_key != ESP_OK) {
        return nvs_fake_faults.erase_key;
    }
    entry_t *entry = find(open->partition, open->namespace_name, key);
    if (entry == NULL) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    entry->used = false;
    s_writes++;
    return ESP_OK;
}

esp_err_t nvs_erase_all(nvs_handle_t handle)
{
    handle_t *open = handle_of(handle);
    if (open->mode != NVS_READWRITE) {
        return ESP_ERR_NVS_READ_ONLY;
    }
    if (nvs_fake_faults.erase_all != ESP_OK) {
        return nvs_fake_faults.erase_all;
    }
    for (int i = 0; i < ENTRIES_MAX; i++) {
        if (s_entries[i].used && strcmp(s_entries[i].partition, open->partition) == 0 &&
            strcmp(s_entries[i].namespace_name, open->namespace_name) == 0) {
            s_entries[i].used = false;
        }
    }
    s_writes++;
    return ESP_OK;
}

/* ---- iteration ---- */

static bool matches(const struct nvs_opaque_iterator_t *iterator, const entry_t *entry)
{
    return entry->used && strcmp(entry->partition, iterator->partition) == 0 &&
           (iterator->any_namespace || strcmp(entry->namespace_name, iterator->namespace_name) == 0) &&
           (iterator->type == NVS_TYPE_ANY || entry->type == iterator->type);
}

static esp_err_t advance(nvs_iterator_t *entry)
{
    for ((*entry)->at++; (*entry)->at < ENTRIES_MAX; (*entry)->at++) {
        if (matches(*entry, &s_entries[(*entry)->at])) {
            return ESP_OK;
        }
    }
    free(*entry);
    *entry = NULL;
    return ESP_ERR_NVS_NOT_FOUND;
}

esp_err_t nvs_entry_find(const char *partition, const char *name, nvs_type_t type, nvs_iterator_t *entry)
{
    *entry = nvs_fake_faults.iterator_alloc ? NULL : calloc(1, sizeof **entry);
    if (*entry == NULL) {
        s_iterator_failures++;
        return ESP_ERR_NO_MEM;
    }
    strcpy((*entry)->partition, partition);
    (*entry)->any_namespace = name == NULL;
    if (name != NULL) {
        strcpy((*entry)->namespace_name, name);
    }
    (*entry)->type = type;
    (*entry)->at = -1;
    return advance(entry);
}

esp_err_t nvs_entry_next(nvs_iterator_t *entry)
{
    return advance(entry);
}

esp_err_t nvs_entry_info(nvs_iterator_t entry, nvs_entry_info_t *info)
{
    const entry_t *at = &s_entries[entry->at];
    strcpy(info->namespace_name, at->namespace_name);
    strcpy(info->key, at->key);
    info->type = at->type;
    return ESP_OK;
}

void nvs_release_iterator(nvs_iterator_t entry)
{
    free(entry);
}

esp_err_t nvs_get_stats(const char *partition, nvs_stats_t *stats)
{
    (void)partition;
    int used = 0;
    for (int i = 0; i < ENTRIES_MAX; i++) {
        used += s_entries[i].used;
    }
    stats->free_entries = (size_t)(ENTRIES_MAX - used);
    return ESP_OK;
}
