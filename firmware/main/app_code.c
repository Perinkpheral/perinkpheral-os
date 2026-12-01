/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "app_code.h"

#include <dirent.h>
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_log.h"
#include "esp_partition.h"
#include "events.h"

#include "app_manifest.h"
#include "app_space.h"
#include "app_store.h"

static const char *TAG = "app_code";

/* Temporary name of a module being written back into its application folder. */
#define PART_FILE "." APP_FILE_MODULE ".part"

#define PARTITION_LABEL   "appcode"
#define PARTITION_SUBTYPE 0x40 /* the "appcode" subtype of partitions.csv */
/* The mark: "PKAP" as stored in flash. An erased sector begins with 0xFFFFFFFF.
 * The mark is written last, after the size and the name, so a module whose write
 * was cut short has none. */
#define SLOT_MAGIC        0x50414b50u
#define COPY_CHUNK_BYTES  1024
#define SECTOR_BYTES      4096
/* A module takes at least one sector; the partition has 80. */
#define EXTENTS_MAX       96

/* Header prefix of a module extent. The size, the name and their check are written
 * before the body and the mark after it, so an interrupted extent is not taken for a
 * module and its body is not read as another header. */
#define CHECK_BYTES 4

typedef struct {
    uint32_t magic;
    uint32_t size;
    char     name[APP_NAME_MAX + 1];
    /* Count of 0 bits in the size and the name, little-endian. Writing only clears
     * bits and erasing only sets them, so an interrupted write or erase leaves the
     * count and the bits disagreeing; such a size and name are not trusted. */
    uint8_t check[CHECK_BYTES];
    uint8_t unused[APP_CODE_HEADER_BYTES - 2 * sizeof(uint32_t) - (APP_NAME_MAX + 1) - CHECK_BYTES];
} slot_header_t;
_Static_assert(sizeof(slot_header_t) == APP_CODE_HEADER_BYTES, "the header is its bytes");

static const esp_partition_t *s_partition;
static const uint8_t         *s_mapped; /* the whole partition, mapped permanently */
static int                    s_sectors;

/* Partition contents by start sector; owned by the main event loop, the only writer. */
static app_space_extent_t s_extents[EXTENTS_MAX];
static int                s_extent_count;

void app_code_start(void)
{
    s_partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, PARTITION_SUBTYPE, PARTITION_LABEL);
    if (s_partition == NULL) {
        ESP_LOGW(TAG, "no partition for the code of applications: they run from their files");
        return;
    }
    esp_partition_mmap_handle_t handle;
    const void                 *mapped;
    if (esp_partition_mmap(s_partition, 0, s_partition->size, ESP_PARTITION_MMAP_DATA, &mapped, &handle) !=
        ESP_OK) {
        ESP_LOGE(TAG, "the partition cannot be mapped");
        s_partition = NULL;
        return;
    }
    s_mapped = mapped;
    s_sectors = (int)(s_partition->size / SECTOR_BYTES);
    ESP_LOGI(TAG, "%d sectors", s_sectors);
}

static int sectors_for(size_t module_bytes)
{
    return (int)((APP_CODE_HEADER_BYTES + module_bytes + SECTOR_BYTES - 1) / SECTOR_BYTES);
}

static const slot_header_t *header_at(int sector)
{
    return (const slot_header_t *)(s_mapped + (size_t)sector * SECTOR_BYTES);
}

/* Sectors taken by the extent that begins at this sector, or 0. A checked size and
 * name make an extent, with or without the mark: the sectors of an interrupted write
 * belong to it until erased, and its body is never scanned for headers. */
static uint32_t zero_bits(const slot_header_t *header)
{
    const uint8_t *covered = (const uint8_t *)header + offsetof(slot_header_t, size);
    uint32_t       zeros = 0;
    for (size_t i = 0; i < offsetof(slot_header_t, check) - offsetof(slot_header_t, size); i++) {
        zeros += 8 - (uint32_t)__builtin_popcount(covered[i]);
    }
    return zeros;
}

static int extent_at(int sector)
{
    const slot_header_t *header = header_at(sector);
    uint32_t             check = 0;
    for (int i = CHECK_BYTES - 1; i >= 0; i--) {
        check = check << 8 | header->check[i];
    }
    bool is_checked = check == zero_bits(header);
    if (!is_checked || header->size < 1 || header->size > MANIFEST_MODULE_MAX_BYTES ||
        sector + sectors_for(header->size) > s_sectors ||
        memchr(header->name, '\0', sizeof header->name) == NULL ||
        !app_manifest_is_valid_name(header->name)) {
        return 0;
    }
    return sectors_for(header->size);
}

/* A whole module: an extent with its mark. */
static bool is_module_at(int sector)
{
    return extent_at(sector) > 0 && header_at(sector)->magic == SLOT_MAGIC;
}

static void scan(void)
{
    s_extent_count = 0;
    for (int sector = 0; sector < s_sectors && s_extent_count < EXTENTS_MAX;) {
        int sectors = extent_at(sector);
        if (sectors == 0) {
            sector++;
            continue;
        }
        s_extents[s_extent_count++] = (app_space_extent_t){ sector, sectors };
        sector += sectors;
    }
}

static int extent_of(const char *app_name)
{
    for (int i = 0; i < s_extent_count; i++) {
        if (is_module_at(s_extents[i].start) && strcmp(header_at(s_extents[i].start)->name, app_name) == 0) {
            return i;
        }
    }
    return -1;
}

const uint8_t *app_code_find(const char *apps_root, const char *app_name, size_t *size)
{
    char        path[APP_STORE_PATH_MAX];
    struct stat module;
    /* An unadopted file takes precedence, even when replacing the cached module failed
     * before its first sector was erased. */
    if (s_partition == NULL || !app_store_is_ready(apps_root, app_name) ||
        snprintf(path, sizeof path, "%s/%s/" APP_FILE_MODULE, apps_root, app_name) >= (int)sizeof path ||
        stat(path, &module) == 0 || errno != ENOENT) {
        return NULL;
    }
    scan();
    int i = extent_of(app_name);
    if (i < 0) {
        return NULL;
    }
    const slot_header_t *header = header_at(s_extents[i].start);
    *size = header->size;
    return (const uint8_t *)header + sizeof(slot_header_t);
}

static int free_sectors_for(const char *app_name)
{
    int free_sectors = s_sectors;
    for (int sector = 0; sector < s_sectors;) {
        int sectors = extent_at(sector);
        if (sectors == 0) {
            sector++;
            continue;
        }
        if (app_name == NULL || strcmp(header_at(sector)->name, app_name) != 0) {
            free_sectors -= sectors;
        }
        sector += sectors;
    }
    return free_sectors;
}

typedef struct {
    const char *app_name;
    int         free_sectors;
} space_query_t;

static void read_space(void *argument)
{
    space_query_t *query = argument;
    query->free_sectors = free_sectors_for(query->app_name);
}

bool app_code_has_space(const char *app_name, size_t module_bytes)
{
    if (s_partition == NULL) {
        return true;
    }
    /* Header validation and use must not span an erase on the main event loop. */
    space_query_t query = { .app_name = app_name };
    return events_call(read_space, &query) && sectors_for(module_bytes) <= query.free_sectors;
}

size_t app_code_free_bytes(void)
{
    if (s_partition == NULL) {
        return 0;
    }
    space_query_t query = { 0 };
    return events_call(read_space, &query) ? (size_t)query.free_sectors * SECTOR_BYTES : 0;
}

/* Erases every sector of an extent, so body bytes that match a header are not found
 * by a scan of the freed sectors. The first sector is erased last, and its mark is
 * cleared before that erase: its header claims the other sectors until they are
 * erased, and a header left by an interrupted erase still matches its check. */
static bool erase_run(int start, int sectors)
{
    static const uint32_t CLEARED = 0;
    return (sectors < 2 || esp_partition_erase_range(s_partition, (size_t)(start + 1) * SECTOR_BYTES,
                                                     (size_t)(sectors - 1) * SECTOR_BYTES) == ESP_OK) &&
           esp_partition_write(s_partition, (size_t)start * SECTOR_BYTES, &CLEARED, sizeof CLEARED) ==
               ESP_OK &&
           esp_partition_erase_range(s_partition, (size_t)start * SECTOR_BYTES, SECTOR_BYTES) == ESP_OK;
}

static bool remove_extent(int extent)
{
    return erase_run(s_extents[extent].start, s_extents[extent].sectors);
}

void app_code_erase_all(void)
{
    if (s_partition == NULL) {
        return;
    }
    scan();
    for (int i = 0; i < s_extent_count; i++) {
        remove_extent(i);
    }
}

/* Copies the file into the lowest free run of sectors that holds it. The
 * application's previous module is erased only after the file passes the size check
 * and opens. Returns false when no run fits or a flash operation fails; the file
 * stays and is adopted at the next app_code_adopt(). */
static bool write_module(const char *app_name, const char *path)
{
    struct stat found;
    if (stat(path, &found) != 0 || found.st_size < 1 || found.st_size > MANIFEST_MODULE_MAX_BYTES) {
        return false;
    }
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return false;
    }
    scan();
    int own = extent_of(app_name);
    if (own >= 0) {
        /* A leftover mark would be found before the new one. */
        if (!remove_extent(own)) {
            fclose(file);
            return false;
        }
        scan();
    }
    int sectors = sectors_for((size_t)found.st_size);
    int sector = app_space_first_fit(s_extents, s_extent_count, s_sectors, sectors);
    if (sector < 0) {
        fclose(file);
        return false;
    }
    size_t start = (size_t)sector * SECTOR_BYTES;
    bool is_stored = esp_partition_erase_range(s_partition, start, (size_t)sectors * SECTOR_BYTES) == ESP_OK;
    slot_header_t header = { .magic = SLOT_MAGIC, .size = (uint32_t)found.st_size };
    strlcpy(header.name, app_name, sizeof header.name);
    uint32_t zeros = zero_bits(&header);
    for (int i = 0; i < CHECK_BYTES; i++) {
        header.check[i] = (uint8_t)(zeros >> (8 * i));
    }
    memset(header.unused, 0xFF, sizeof header.unused);
    /* All but the mark is written first; the size, the name and the check go in one
     * write. From then the run is one extent whatever the body holds. */
    bool is_begun = is_stored && esp_partition_write(s_partition, start + sizeof header.magic,
                                                     (const uint8_t *)&header + sizeof header.magic,
                                                     sizeof header - sizeof header.magic) == ESP_OK;
    is_stored = is_begun;
    uint32_t       size = 0;
    static uint8_t chunk[COPY_CHUNK_BYTES]; /* main event loop only */
    size_t         count;
    while (is_stored && (count = fread(chunk, 1, sizeof chunk, file)) > 0) {
        is_stored = size + count <= header.size &&
                    esp_partition_write(s_partition, start + sizeof(slot_header_t) + size, chunk, count) ==
                        ESP_OK;
        size += (uint32_t)count;
    }
    is_stored = is_stored && !ferror(file) && size == header.size;
    fclose(file);
    if (is_stored) {
        is_stored = esp_partition_write(s_partition, start, &header.magic, sizeof header.magic) == ESP_OK;
    }
    if (is_begun && !is_stored) {
        erase_run(sector, sectors); /* erase refused: retried at the next adoption */
    }
    return is_stored;
}

/* Writes a module from the partition back into its folder as the file it came as,
 * whole or not at all. It is written beside and renamed only when complete, so a
 * power loss leaves a part file that the start discards, never a short module that
 * would replace the one in the partition. */
static bool write_back(int extent, const char *path, const char *apps_root, const char *app_name)
{
    const slot_header_t *header = header_at(s_extents[extent].start);
    char                 part[APP_STORE_PATH_MAX];
    if (snprintf(part, sizeof part, "%s/%s/" PART_FILE, apps_root, app_name) >= (int)sizeof part) {
        return false;
    }
    FILE *file = fopen(part, "wb");
    if (file == NULL) {
        return false;
    }
    bool is_written = fwrite((const uint8_t *)header + sizeof(slot_header_t), 1, header->size, file) ==
                      header->size;
    is_written = fclose(file) == 0 && is_written && rename(part, path) == 0;
    if (!is_written) {
        remove(part);
    }
    return is_written;
}

/* Moves modules down one at a time until they are packed from the start and the
 * free sectors form one run at the end. A moving module is a file in its folder
 * first, so after a power loss the next start adopts it again. */
static void pack(const char *apps_root)
{
    for (int moved = 0; moved < EXTENTS_MAX; moved++) {
        scan();
        int extent = app_space_to_move(s_extents, s_extent_count);
        if (extent < 0) {
            return;
        }
        char name[APP_NAME_MAX + 1];
        char path[APP_STORE_PATH_MAX];
        strlcpy(name, header_at(s_extents[extent].start)->name, sizeof name);
        if (!is_module_at(s_extents[extent].start) || !app_store_is_ready(apps_root, name)) {
            return;
        }
        struct stat existing;
        if (snprintf(path, sizeof path, "%s/%s/" APP_FILE_MODULE, apps_root, name) >= (int)sizeof path ||
            stat(path, &existing) == 0 || errno != ENOENT || !write_back(extent, path, apps_root, name)) {
            ESP_LOGW(TAG, "\"%s\" cannot be moved: no room for it as a file", name);
            return;
        }
        if (!write_module(name, path)) {
            ESP_LOGW(TAG, "\"%s\" was not moved back: it runs from its file", name);
            return;
        }
        remove(path);
    }
}

/* Erases modules whose application has no folder. */
static void remove_orphans(const char *apps_root)
{
    scan();
    for (int i = 0; i < s_extent_count; i++) {
        char        path[APP_STORE_PATH_MAX];
        struct stat folder;
        if (snprintf(path, sizeof path, "%s/%s", apps_root, header_at(s_extents[i].start)->name) <
                (int)sizeof path &&
            stat(path, &folder) != 0 && errno == ENOENT) {
            remove_extent(i);
        }
    }
}

/* Stores the module into the partition; compacts the other modules first when no
 * single free run holds it but the total free space does. */
static bool store(const char *app_name, const char *path, const char *apps_root)
{
    if (write_module(app_name, path)) {
        return true;
    }
    struct stat found;
    scan();
    if (stat(path, &found) != 0 ||
        app_space_free(s_extents, s_extent_count, s_sectors) < sectors_for((size_t)found.st_size)) {
        return false;
    }
    pack(apps_root);
    return write_module(app_name, path);
}

/* Erases extents without a mark (an interrupted write) before anything is placed:
 * their body is not a module. */
static void remove_unfinished(void)
{
    scan();
    for (int i = 0; i < s_extent_count; i++) {
        if (!is_module_at(s_extents[i].start)) {
            remove_extent(i);
        }
    }
}

void app_code_adopt(const char *apps_root)
{
    if (s_partition == NULL) {
        return;
    }
    remove_unfinished();
    DIR *directory = opendir(apps_root);
    if (directory == NULL) {
        return;
    }
    bool was_read = false;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(directory);
        if (entry == NULL) {
            was_read = errno == 0;
            break;
        }
        char path[APP_STORE_PATH_MAX];
        if (!app_store_is_ready(apps_root, entry->d_name) ||
            snprintf(path, sizeof path, "%s/%s/" APP_FILE_MODULE, apps_root, entry->d_name) >=
                (int)sizeof path) {
            continue;
        }
        char part[APP_STORE_PATH_MAX];
        if (snprintf(part, sizeof part, "%s/%s/" PART_FILE, apps_root, entry->d_name) < (int)sizeof part) {
            remove(part); /* leftover of an interrupted write-back: the partition has the module */
        }
        struct stat module;
        if (stat(path, &module) != 0) {
            continue; /* already in the partition, or not an application */
        }
        if (store(entry->d_name, path, apps_root)) {
            remove(path);
            ESP_LOGI(TAG, "\"%s\" is in the partition", entry->d_name);
        } else {
            ESP_LOGW(TAG, "\"%s\" found no room: it runs from its file", entry->d_name);
        }
    }
    if (closedir(directory) == 0 && was_read) {
        /* Only an available directory can establish that an app was removed. */
        struct stat root;
        if (stat(apps_root, &root) == 0 && S_ISDIR(root.st_mode)) {
            remove_orphans(apps_root);
        }
    }
}
