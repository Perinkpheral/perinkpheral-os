/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "launcher.h"
#include "app_install.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mbedtls/sha256.h"

#include "json_tree.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_code.h"
#include "app_host.h"
#include "app_kv.h"
#include "app_scene.h"
#include "app_store.h"
#include "menu_order.h"
#include "settings.h"
#include "storage.h"

static const char *TAG = "launcher";

#define BUILT_IN_PAGES     3 /* the system applications: Settings, About and Setup */
#define INSTALLED_APPS_MAX LAUNCHER_INSTALLED_MAX
_Static_assert(LAUNCHER_INSTALLED_MAX == LAUNCHER_ENTRIES_MAX - BUILT_IN_PAGES,
               "the menu has a row for every application and every system one");

/* The menu points at the titles in here. */
static app_manifest_t    s_installed[INSTALLED_APPS_MAX];
static scene_t          *s_app_scenes[INSTALLED_APPS_MAX];
static int               s_installed_count;
static uint32_t          s_conflicting_ids[INSTALLED_APPS_MAX];
static int               s_conflicting_count;
static volatile uint32_t s_installed_version; /* odd while the list is being reloaded */

static menu_entry_t s_entries[LAUNCHER_ENTRIES_MAX];
static int          s_entry_count;

/* The system applications are part of the firmware, built from firmware/system.
 * Their names begin with "sys.", which no installed application's name can. */
#define SYSTEM_NAME_PREFIX "sys."

#define SYSTEM_APP(name)                                                                                     \
    extern const uint8_t system_##name##_wasm_start[] asm("_binary_system_" #name "_wasm_start");            \
    extern const uint8_t system_##name##_wasm_end[] asm("_binary_system_" #name "_wasm_end");                \
    extern const char    system_##name##_manifest_start[] asm("_binary_system_" #name "_manifest_start");    \
    extern const uint8_t system_##name##_strings_ru_start[] asm("_binary_system_" #name                      \
                                                                "_strings_ru_start");                        \
    extern const uint8_t system_##name##_strings_ru_end[] asm("_binary_system_" #name "_strings_ru_end");    \
    extern const char    system_##name##_manifest_ru_start[] asm("_binary_system_" #name "_manifest_ru_start")
SYSTEM_APP(setup);
SYSTEM_APP(settings);
SYSTEM_APP(about);

/* In the order the menu lists them, after the installed ones. */
enum { SYSTEM_SETTINGS, SYSTEM_ABOUT, SYSTEM_IN_MENU, SYSTEM_SETUP = SYSTEM_IN_MENU, SYSTEM_APP_COUNT };

static app_manifest_t s_system[SYSTEM_APP_COUNT];
static scene_t       *s_system_scenes[SYSTEM_APP_COUNT];

static void apply_translated_title(app_manifest_t *manifest);

/* NULL when the manifest it was built with is not one this host reads: a build
 * error, logged. */
static scene_t *system_app_scene(app_manifest_t *manifest, const char *manifest_text, const uint8_t *wasm,
                                 size_t wasm_size)
{
    app_manifest_result_t result = app_manifest_parse(manifest_text, manifest);
    if (result != APP_MANIFEST_OK || strlen(SYSTEM_NAME_PREFIX) + strlen(manifest->name) > APP_NAME_MAX) {
        ESP_LOGE(TAG, "a system application's manifest: %s", app_manifest_result_text(result));
        return NULL;
    }
    memmove(manifest->name + strlen(SYSTEM_NAME_PREFIX), manifest->name, strlen(manifest->name) + 1);
    memcpy(manifest->name, SYSTEM_NAME_PREFIX, strlen(SYSTEM_NAME_PREFIX));
    apply_translated_title(manifest);
    return app_scene_borrow(manifest, NULL, wasm, wasm_size, app_host_services());
}

/* What the host calls an application: a number made of its code and its manifest,
 * so that another version is another application to whatever waited for the old
 * one, and the same version installed again is the same. Never 0, and never
 * negative as an int. */
#define HASH_CHUNK_BYTES 512

#define SHA256_BYTES 32

static uint32_t id_of(const char *app_name, const uint8_t *code, size_t code_size, const char *manifest,
                      const char *suffix)
{
    if (manifest == NULL) {
        return 0;
    }
    mbedtls_sha256_context hash;
    uint8_t                digest[SHA256_BYTES];
    mbedtls_sha256_init(&hash);
    mbedtls_sha256_starts(&hash, 0);
    if (code != NULL) {
        mbedtls_sha256_update(&hash, code, code_size);
    } else {
        /* It has no slot: the module is a file. */
        char path[APP_STORE_PATH_MAX];
        snprintf(path, sizeof path, "%s/%s/" APP_FILE_MODULE "%s", STORAGE_APPS_ROOT, app_name, suffix);
        FILE          *module = fopen(path, "rb");
        static uint8_t chunk[HASH_CHUNK_BYTES]; /* only the main event loop hashes packages */
        size_t         count;
        while (module != NULL && (count = fread(chunk, 1, sizeof chunk, module)) > 0) {
            mbedtls_sha256_update(&hash, chunk, count);
        }
        bool is_read = module != NULL && !ferror(module);
        if (module != NULL) {
            is_read = fclose(module) == 0 && is_read;
        }
        if (!is_read) {
            mbedtls_sha256_free(&hash);
            return 0;
        }
    }
    mbedtls_sha256_update(&hash, (const uint8_t *)manifest, strlen(manifest));
    mbedtls_sha256_finish(&hash, digest);
    mbedtls_sha256_free(&hash);
    /* The first four bytes, the sign bit off: an id is a positive number to an
     * application that asks for it. */
    uint32_t id = ((uint32_t)digest[0] << 24 | (uint32_t)digest[1] << 16 | (uint32_t)digest[2] << 8 |
                   digest[3]) &
                  INT32_MAX;
    return id != 0 ? id : 1;
}

/* The title the application has for the device's language, when it has one that
 * fits: what the menu, the page and Settings then call it. */
static void apply_translated_title(app_manifest_t *manifest)
{
    appconf_t settings;
    settings_read(&settings);
    if (strcmp(settings.language, "en") == 0) {
        return;
    }
    char   file[sizeof "manifest." + APPCONF_LANGUAGE_MAX];
    size_t size;
    snprintf(file, sizeof file, "manifest.%s", settings.language);
    const uint8_t *embedded = launcher_system_file(manifest->name, file, &size);
    char   *text = embedded == NULL
                       ? app_store_read_translation(STORAGE_APPS_ROOT, manifest->name, settings.language)
                       : NULL;
    json_t *translation = embedded != NULL ? json_parse((const char *)embedded)
                          : text != NULL   ? json_parse(text)
                                           : NULL;
    free(text);
    const json_t *title = json_get(translation, "title");
    if (json_is_string(title) && title->text[0] != '\0' && strlen(title->text) < sizeof manifest->title) {
        strcpy(manifest->title, title->text);
    }
    json_free(translation);
}

static void read_installed(void)
{
    /* A module that came as a file goes into its slot first. */
    if (storage_is_mounted()) {
        app_code_adopt(STORAGE_APPS_ROOT);
    }
    s_installed_count = app_store_list(STORAGE_APPS_ROOT, s_installed, INSTALLED_APPS_MAX);
    ESP_LOGI(TAG, "%d applications installed", s_installed_count);
    for (int i = 0; i < s_installed_count; i++) {
        apply_translated_title(&s_installed[i]);
    }
    /* By the titles shown: sys_app_list() gives them in this order. */
    app_store_sort_by_title(s_installed, s_installed_count);
    for (int i = 0; i < s_installed_count; i++) {
        /* Run from its slot, in place; one that has none is read from its file into
         * memory. */
        size_t         size = 0;
        const uint8_t *code = app_code_find(STORAGE_APPS_ROOT, s_installed[i].name, &size);
        char          *manifest = app_store_read_manifest(STORAGE_APPS_ROOT, s_installed[i].name);
        s_installed[i].id = id_of(s_installed[i].name, code, size, manifest, "");
        free(manifest);
    }
    bool conflicts[INSTALLED_APPS_MAX] = { false };
    s_conflicting_count = 0;
    for (int i = 0; i < s_installed_count; i++) {
        conflicts[i] = app_manifest_id_conflicts(s_installed, s_installed_count, s_installed[i].name,
                                                 s_installed[i].id);
        if (conflicts[i]) {
            s_conflicting_ids[s_conflicting_count++] = s_installed[i].id;
        }
    }
    int accepted = 0;
    for (int i = 0; i < s_installed_count; i++) {
        if (conflicts[i] || s_installed[i].id == 0) {
            ESP_LOGE(TAG, "%s: invalid or duplicate application id", s_installed[i].name);
            continue;
        }
        s_installed[accepted] = s_installed[i];
        size_t         size = 0;
        const uint8_t *code = app_code_find(STORAGE_APPS_ROOT, s_installed[accepted].name, &size);
        /* Compaction only writes subsequent slots. This entry stays put until
         * launcher_reload drops and destroys its scene. */
        s_app_scenes[accepted] = app_scene_borrow(&s_installed[accepted], STORAGE_APPS_ROOT, code, size,
                                                  app_host_services());
        accepted++;
    }
    s_installed_count = accepted;
}

/* Called on the main event loop before committing the staged package. */
bool launcher_incoming_id_is_unique(const char *app_name, const char *manifest)
{
    uint32_t id = id_of(app_name, NULL, 0, manifest, ".new");
    if (id == 0 || app_manifest_id_conflicts(s_installed, s_installed_count, app_name, id)) {
        return false;
    }
    for (int i = 0; i < s_conflicting_count; i++) {
        if (s_conflicting_ids[i] == id) {
            return false;
        }
    }
    return true;
}

/* Only the main event loop lists applications and keeps their order. */
static char s_order[MENU_ORDER_MAX];

/* What the menu lists, in the order the user set: the installed applications and
 * the system ones, one installed since at the top. With no order set, the installed
 * ones and then the system ones. */
static void list_entries(void)
{
    s_entry_count = 0;
    for (int i = 0; i < s_installed_count; i++) {
        if (s_app_scenes[i] != NULL) {
            s_entries[s_entry_count++] = (menu_entry_t){ s_installed[i].title,
                                                         s_installed[i].has_icon ? s_installed[i].icon : NULL,
                                                         s_app_scenes[i], s_installed[i].name };
        }
    }
    for (int i = 0; i < SYSTEM_IN_MENU; i++) {
        if (s_system_scenes[i] != NULL) {
            s_entries[s_entry_count++] = (menu_entry_t){ s_system[i].title,
                                                         s_system[i].has_icon ? s_system[i].icon : NULL,
                                                         s_system_scenes[i], s_system[i].name };
        }
    }
    settings_load_menu_order(s_order, sizeof s_order);
    menu_order_apply(s_entries, s_entry_count, s_order);
}

void launcher_save_order(const menu_entry_t *entries, int count)
{
    if (menu_order_write(entries, count, s_order, sizeof s_order) &&
        settings_save_menu_order(s_order) == ESP_OK) {
        ESP_LOGI(TAG, "the menu's order kept");
    } else {
        ESP_LOGW(TAG, "the menu's order could not be kept");
    }
}

launcher_order_result_t launcher_reorder_apps(const char *const *names, int count)
{
    if (names == NULL || count != s_installed_count) {
        return LAUNCHER_ORDER_NOT_A_SET;
    }
    bool taken[LAUNCHER_INSTALLED_MAX] = { false };
    for (int k = 0; k < count; k++) {
        if (names[k] == NULL) {
            return LAUNCHER_ORDER_NOT_A_SET;
        }
        bool found = false;
        for (int j = 0; j < s_installed_count; j++) {
            if (!taken[j] && strcmp(names[k], s_installed[j].name) == 0) {
                taken[j] = true;
                found = true;
                break;
            }
        }
        if (!found) {
            return LAUNCHER_ORDER_NOT_A_SET;
        }
    }
    int source[LAUNCHER_INSTALLED_MAX], slots[LAUNCHER_INSTALLED_MAX];
    int places = 0;
    for (int k = 0; k < count; k++) {
        source[k] = -1;
        for (int i = 0; i < s_entry_count; i++) {
            if (s_entries[i].name != NULL && strcmp(s_entries[i].name, names[k]) == 0) {
                source[k] = i;
                break;
            }
        }
        if (source[k] < 0) {
            /* An installed application the menu does not list: nothing to place. */
            return LAUNCHER_ORDER_NOT_A_SET;
        }
    }
    for (int i = 0; i < s_entry_count; i++) {
        const char *name = s_entries[i].name;
        for (int k = 0; name != NULL && k < count; k++) {
            if (strcmp(name, names[k]) == 0) {
                slots[places++] = i;
                break;
            }
        }
    }
    /* The order the menu will hold, written before the entries move. */
    size_t used = 0;
    bool   fits = true;
    int    k = 0;
    for (int i = 0; i < s_entry_count; i++) {
        const char *piece = s_entries[i].name;
        for (int p = 0; p < places; p++) {
            if (slots[p] == i) {
                piece = names[k++];
                break;
            }
        }
        size_t length = piece != NULL ? strlen(piece) : 0;
        if (length == 0 || used + length + 1 >= sizeof s_order) {
            fits = false;
            break;
        }
        memcpy(s_order + used, piece, length);
        used += length;
        s_order[used++] = '\n';
    }
    if (!fits) {
        s_order[0] = '\0';
        return LAUNCHER_ORDER_NOT_SAVED;
    }
    s_order[used] = '\0';
    if (settings_save_menu_order(s_order) != ESP_OK) {
        return LAUNCHER_ORDER_NOT_SAVED;
    }
    /* The entries move among the installed places only; a carried entry closes the cycle. */
    bool visited[LAUNCHER_INSTALLED_MAX] = { false };
    for (int j = 0; j < places; j++) {
        if (visited[j]) {
            continue;
        }
        menu_entry_t carried = s_entries[slots[j]];
        int          cur = j;
        while (true) {
            visited[cur] = true;
            int giver = source[cur];
            if (giver == slots[j]) {
                break;
            }
            int from = -1;
            for (int p = 0; p < places; p++) {
                if (slots[p] == giver) {
                    from = p;
                    break;
                }
            }
            s_entries[slots[cur]] = s_entries[giver];
            cur = from;
        }
        s_entries[slots[cur]] = carried;
    }
    ESP_LOGI(TAG, "the menu's order set from the page");
    return LAUNCHER_ORDER_KEPT;
}

bool launcher_remove(const char *app_name, bool forgets)
{
    if (app_install_app_is_busy(app_name)) {
        return false;
    }
    if (!app_store_remove(STORAGE_APPS_ROOT, app_name)) {
        return false;
    }
    /* Its code stays in the code partition until the list is reloaded: an instance may
     * still run from it, and its last handlers have yet to run. Reinstalled, it counts
     * as a new installation, whatever its store kept. */
    app_kv_remove_host_record(app_name);
    if (forgets) {
        app_kv_erase(app_name);
    }
    /* Installed again, it comes first, as anything new does. */
    settings_load_menu_order(s_order, sizeof s_order);
    if (menu_order_remove(s_order, app_name)) {
        settings_save_menu_order(s_order);
    }
    return true;
}

/* The compiler keeps the copy between the two reads of the version: one core, so
 * nothing else would move it. */
#define FENCE() __atomic_signal_fence(__ATOMIC_SEQ_CST)

int launcher_read_installed(app_manifest_t *copy, int capacity)
{
    for (;;) {
        uint32_t version = s_installed_version;
        if ((version & 1) != 0) {
            /* The main event loop is reloading the list from flash, for milliseconds: a
             * higher-priority reader spinning here would keep it from finishing, so every
             * reader waits a tick whatever its priority. */
            vTaskDelay(1);
            continue;
        }
        FENCE();
        int count = s_installed_count < capacity ? s_installed_count : capacity;
        memcpy(copy, s_installed, (size_t)count * sizeof *copy);
        FENCE();
        if (version == s_installed_version) {
            return count;
        }
    }
}

void launcher_reload(launcher_drop_fn drop, void *context)
{
    for (int i = 0; i < s_installed_count; i++) {
        if (s_app_scenes[i] != NULL) {
            drop(s_app_scenes[i], context);
            app_scene_destroy(s_app_scenes[i]);
            s_app_scenes[i] = NULL;
        }
    }
    s_installed_version++;
    FENCE();
    read_installed();
    FENCE();
    s_installed_version++;
    list_entries();
}

/* A system application's words in another language, which lie in the firmware
 * beside it: its table of strings ("strings.<language>") or the part of its
 * manifest a person reads ("manifest.<language>"). NULL: it has none. */
const uint8_t *launcher_system_file(const char *app_name, const char *file, size_t *size)
{
#define WORDS_OF(name)                                                                                       \
    {                                                                                                        \
        SYSTEM_NAME_PREFIX #name, system_##name##_strings_ru_start, system_##name##_strings_ru_end,          \
            system_##name##_manifest_ru_start                                                                \
    }
    static const struct {
        const char    *name;
        const uint8_t *strings, *strings_end;
        const char    *manifest;
    } WORDS[] = { WORDS_OF(setup), WORDS_OF(settings), WORDS_OF(about) };
#undef WORDS_OF
    for (size_t i = 0; i < sizeof WORDS / sizeof WORDS[0]; i++) {
        if (strcmp(WORDS[i].name, app_name) != 0) {
            continue;
        }
        if (strcmp(file, "strings.ru") == 0) {
            *size = (size_t)(WORDS[i].strings_end - WORDS[i].strings);
            return WORDS[i].strings;
        }
        if (strcmp(file, "manifest.ru") == 0) {
            *size = strlen(WORDS[i].manifest);
            return (const uint8_t *)WORDS[i].manifest;
        }
    }
    return NULL;
}

void launcher_start(void)
{
    /* An install the power stopped is finished, or cleared away, first. */
    app_store_recover(STORAGE_APPS_ROOT);
    read_installed();
    s_system_scenes[SYSTEM_SETTINGS] = system_app_scene(
        &s_system[SYSTEM_SETTINGS], system_settings_manifest_start, system_settings_wasm_start,
        (size_t)(system_settings_wasm_end - system_settings_wasm_start));
    s_system_scenes[SYSTEM_ABOUT] = system_app_scene(
        &s_system[SYSTEM_ABOUT], system_about_manifest_start, system_about_wasm_start,
        (size_t)(system_about_wasm_end - system_about_wasm_start));
    /* Shown when the device has no network, not to be opened. */
    s_system_scenes[SYSTEM_SETUP] = system_app_scene(
        &s_system[SYSTEM_SETUP], system_setup_manifest_start, system_setup_wasm_start,
        (size_t)(system_setup_wasm_end - system_setup_wasm_start));
    list_entries();
}

scene_t *launcher_setup(void)
{
    return s_system_scenes[SYSTEM_SETUP];
}

scene_t *launcher_scene(const char *name)
{
    for (int i = 0; i < SYSTEM_APP_COUNT; i++) {
        if (s_system_scenes[i] != NULL && strcmp(s_system[i].name, name) == 0) {
            return s_system_scenes[i];
        }
    }
    return launcher_app_scene(name);
}

scene_t *launcher_about(void)
{
    return s_system_scenes[SYSTEM_ABOUT];
}

menu_entry_t *launcher_entries(int *count)
{
    *count = s_entry_count;
    return s_entries;
}

const app_manifest_t *launcher_installed(int *count)
{
    *count = s_installed_count;
    return s_installed;
}

const app_manifest_t *launcher_find(const char *app_name)
{
    for (int i = 0; i < s_installed_count; i++) {
        if (strcmp(s_installed[i].name, app_name) == 0) {
            return &s_installed[i];
        }
    }
    return NULL;
}

const app_manifest_t *launcher_find_id(uint32_t app_id)
{
    for (int i = 0; i < s_installed_count; i++) {
        if (s_installed[i].id == app_id) {
            return &s_installed[i];
        }
    }
    return NULL;
}

scene_t *launcher_app_scene(const char *app_name)
{
    for (int i = 0; i < s_installed_count; i++) {
        if (strcmp(s_installed[i].name, app_name) == 0) {
            return s_app_scenes[i];
        }
    }
    return NULL;
}

const char *launcher_app_name(const scene_t *scene)
{
    for (int i = 0; i < s_installed_count; i++) {
        if (s_app_scenes[i] == scene) {
            return s_installed[i].name;
        }
    }
    return NULL;
}
