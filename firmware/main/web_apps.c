/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "app_certificate.h"
#include "web_apps.h"
#include "web_app_settings.h"
#include "web_settings_json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json_tree.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "mbedtls/sha256.h"
#include "mbedtls/x509_crt.h"

#include "app_delivery.h"
#include "app_kv.h"
#include "app_code.h"
#include "app_install.h"
#include "app_manifest.h"
#include "app_space.h"
#include "app_store.h"
#include "catalog.h"
#include "host_api.h"
#include "events.h"
#include "gfx_icons.h"
#include "glyphs.h"
#include "words.h"
#include "host.h"
#include "launcher.h"
#include "power.h"
#include "poller.h"
#include "settings.h"
#include "storage.h"
#include "web_server.h"
#include "units.h"

static const char *TAG = "web_apps";
static const char  FETCH_NO_MEMORY[] = "Not enough memory.";

#define APP_NAME_BUFFER         (APP_NAME_MAX + 1)
#define BODY_MAX                2048
/* Every setting at 255 bytes in JSON, where quotes and backslashes double the size, with its key
 * and punctuation. */
#define SETTINGS_BODY_MAX       (APP_SETTINGS_MAX * 576)
#define SHA256_BYTES            32
/* Holds 500 applications of a few hundred bytes each. */
#define CATALOG_INDEX_MAX_BYTES (512 * 1024)

/* Copies the installed applications for this request; the list belongs to the main
 * event loop. Returns NULL when there is no memory; the caller frees it. */
static app_manifest_t *read_installed(int *count)
{
    app_manifest_t *copy = malloc(LAUNCHER_INSTALLED_MAX * sizeof *copy);
    *count = copy != NULL ? launcher_read_installed(copy, LAUNCHER_INSTALLED_MAX) : 0;
    return copy;
}

static bool is_installed(const char *app_name)
{
    int             count;
    app_manifest_t *installed = read_installed(&count);
    bool            found = false;
    for (int i = 0; i < count && !found; i++) {
        found = strcmp(installed[i].name, app_name) == 0;
    }
    free(installed);
    return found;
}

static bool asked_app(httpd_req_t *request, char name[APP_NAME_BUFFER])
{
    return web_query_value(request, "app", name, APP_NAME_BUFFER) && is_installed(name);
}

typedef struct {
    char name[APP_NAME_BUFFER];
    char title[APP_TITLE_MAX * MANIFEST_TEXT_BYTES_PER_CHARACTER + 1];
    char version[APP_VERSION_MAX + 1];
} app_list_entry_t;

typedef struct {
    int              count;
    app_list_entry_t entries[LAUNCHER_INSTALLED_MAX];
} app_list_t;

static void copy_app_list(void *argument)
{
    app_list_t           *list = argument;
    const app_manifest_t *installed = launcher_installed(&list->count);
    for (int index = 0; index < list->count; index++) {
        app_list_entry_t *entry = &list->entries[index];
        strcpy(entry->name, installed[index].name);
        strcpy(entry->title, installed[index].title);
        strcpy(entry->version, installed[index].version);
    }
}

/* Returns NULL when there is no translation. An unreadable or unparsable one counts as
 * none: the application is listed in English so it can still be set up or removed. */
static json_t *translation_of(const char *app_name)
{
    appconf_t settings;
    settings_read(&settings);
    if (strcmp(settings.language, "en") == 0) {
        return NULL;
    }
    char file[APP_FILE_NAME_MAX + 1];
    snprintf(file, sizeof file, "manifest.%s", settings.language);
    if (app_store_file_size(STORAGE_APPS_ROOT, app_name, file) < 0) {
        return NULL;
    }
    char   *text = app_store_read_translation(STORAGE_APPS_ROOT, app_name, settings.language);
    json_t *translation = text != NULL ? json_parse(text) : NULL;
    free(text);
    if (translation == NULL) {
        ESP_LOGW(TAG, "%s: %s cannot be read, listed in English", app_name, file);
    }
    return translation;
}

/* Labels are translated separately from option values. */
static bool translate_setting(json_t *setting, const json_t *translated)
{
    static const char *const WORDS[] = { "title", "help" };
    for (size_t i = 0; i < sizeof WORDS / sizeof WORDS[0]; i++) {
        const json_t *text = json_get(translated, WORDS[i]);
        if (json_is_string(text) && text->text[0] != '\0') {
            json_remove(setting, WORDS[i]);
            if (json_add_string(setting, WORDS[i], text->text) == NULL) {
                return false;
            }
        }
    }
    const json_t *names = json_get(translated, "options");
    const json_t *options = json_get(setting, "options");
    if (!json_is_object(names) || !json_is_array(options)) {
        return true;
    }
    json_t *labels = json_add_item(setting, "labels", json_new_array());
    if (labels == NULL) {
        return false;
    }
    const json_t *option;
    json_for_each(option, options)
    {
        const json_t *label = json_is_string(option) ? json_get(names, option->text) : NULL;
        json_t       *item = json_new_string(json_is_string(label)    ? label->text
                                             : json_is_string(option) ? option->text
                                                                      : "");
        if (item == NULL) {
            return false;
        }
        json_array_add(labels, item);
    }
    return true;
}

/* Writes the certificate authority's name (subject CN); empty when the file is not a
 * certificate. */
static void authority_of(const char *app_name, const char *file, char *name, size_t size)
{
    name[0] = '\0';
    long     length = app_store_file_size(STORAGE_APPS_ROOT, app_name, file);
    uint8_t *bytes = length > 0 && length <= MANIFEST_CERTIFICATE_MAX_BYTES ? malloc((size_t)length + 1)
                                                                            : NULL;
    if (bytes == NULL ||
        app_store_read_file(STORAGE_APPS_ROOT, app_name, file, 0, bytes, (size_t)length) != length) {
        free(bytes);
        return;
    }
    bytes[length] = '\0';
    mbedtls_x509_crt certificate;
    mbedtls_x509_crt_init(&certificate);
    char subject[256];
    if (app_certificate_parse(&certificate, bytes, (size_t)length) &&
        mbedtls_x509_dn_gets(subject, sizeof subject, &certificate.subject) > 0) {
        const char *common = strstr(subject, "CN=");
        if (common != NULL) {
            common += 3;
            snprintf(name, size, "%.*s", (int)strcspn(common, ","), common);
        }
    }
    mbedtls_x509_crt_free(&certificate);
    free(bytes);
}

/* "trusts": names of the certificate authorities trusted besides the esp_crt_bundle
 * set, shown by the page first. */
static bool add_trusts(json_t *app, const char *app_name, const json_t *manifest)
{
    const json_t *certificates = json_get(manifest, "certificates");
    if (!json_is_array(certificates) || certificates->child == NULL) {
        return true;
    }
    json_t *trusts = json_add_item(app, "trusts", json_new_array());
    if (trusts == NULL) {
        return false;
    }
    const json_t *file;
    json_for_each(file, certificates)
    {
        if (!json_is_string(file) || !app_store_is_file_name(file->text)) {
            return false;
        }
        char name[96];
        authority_of(app_name, file->text, name, sizeof name);
        json_t *item = json_new_string(name[0] != '\0' ? name : file->text);
        if (item == NULL) {
            return false;
        }
        json_array_add(trusts, item);
    }
    return true;
}

static bool add_settings(json_t *app, json_t *manifest, const json_t *translation, const char *app_name)
{
    static const char *const FACTS[] = { "hosts",      "polls",     "intents", "system",     "writes_files",
                                         "fullscreen", "companion", "icon",    "description" };
    const json_t            *translated = json_get(translation, "description");
    if (json_is_string(translated)) {
        json_remove(manifest, "description");
        if (json_add_string(app, "description", translated->text) == NULL) {
            return false;
        }
    }
    for (size_t i = 0; i < sizeof FACTS / sizeof FACTS[0]; i++) {
        json_t *fact = json_detach(manifest, FACTS[i]);
        if (fact != NULL && json_add_item(app, FACTS[i], fact) == NULL) {
            return false;
        }
    }

    json_t *settings = json_detach(manifest, "settings");
    settings = json_add_item(app, "settings", settings != NULL ? settings : json_new_array());
    json_t *values = json_add_item(app, "values", json_new_object());
    if (settings == NULL || values == NULL) {
        return false;
    }
    json_t *setting;
    json_for_each(setting, settings)
    {
        const json_t *key = json_get(setting, "key");
        const json_t *type = json_get(setting, "type");
        if (json_is_string(key) && json_is_string(type) &&
            (!translate_setting(setting, json_get(json_get(translation, "settings"), key->text)) ||
             !web_app_settings_value(values, setting, app_name, key->text, type->text))) {
            return false;
        }
    }
    return true;
}

static char *app_list_json(const app_list_entry_t *entry)
{
    json_t *app = json_new_object();
    if (app == NULL || json_add_string(app, "name", entry->name) == NULL ||
        json_add_string(app, "title", entry->title) == NULL ||
        json_add_string(app, "version", entry->version) == NULL) {
        json_free(app);
        return NULL;
    }

    char   *manifest_text = app_store_read_manifest(STORAGE_APPS_ROOT, entry->name);
    json_t *manifest = manifest_text != NULL ? json_parse(manifest_text) : NULL;
    free(manifest_text);
    json_t *translation = manifest != NULL ? translation_of(entry->name) : NULL;
    bool    complete = manifest != NULL && add_trusts(app, entry->name, manifest) &&
                       add_settings(app, manifest, translation, entry->name);
    json_free(translation);
    json_free(manifest);
    char *text = complete ? json_print(app) : NULL;
    json_free(app);
    return text;
}

static esp_err_t list_unavailable(httpd_req_t *request)
{
    httpd_resp_set_status(request, "503 Service Unavailable");
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_sendstr(request, "{\"error\":\"Applications unavailable.\"}");
}

static esp_err_t handle_list(httpd_req_t *request)
{
    app_list_t *list = malloc(sizeof *list);
    if (list == NULL || !events_call(copy_app_list, list)) {
        free(list);
        return list_unavailable(request);
    }

    httpd_resp_set_type(request, "application/json");
    esp_err_t result = ESP_OK;
    for (int i = 0; i < list->count; i++) {
        char *text = app_list_json(&list->entries[i]);
        if (text == NULL) {
            free(list);
            if (i == 0) {
                return list_unavailable(request);
            }
            /* No final chunk on failure: the server closes the connection and the client rejects
             * the truncated response. */
            return ESP_FAIL;
        }
        result = httpd_resp_send_chunk(request, i == 0 ? "[" : ",", 1);
        if (result == ESP_OK) {
            result = httpd_resp_sendstr_chunk(request, text);
        }
        free(text);
        if (result != ESP_OK) {
            break;
        }
    }
    bool empty = list->count == 0;
    free(list);
    if (result == ESP_OK) {
        result = httpd_resp_sendstr_chunk(request, empty ? "[]" : "]");
    }
    return result == ESP_OK ? httpd_resp_send_chunk(request, NULL, 0) : result;
}

/* Checks a form as a whole before storing: one invalid value refuses all. `problem`
 * names it. */
static bool are_acceptable(const char *manifest, const json_t *wanted, const char **problem)
{
    const json_t *value;
    json_for_each(value, wanted)
    {
        if (!json_is_string(value) ||
            !app_manifest_accepts_setting(manifest, value->name, value->text, NULL)) {
            *problem = value->name;
            return false;
        }
    }
    return true;
}

/* Runs in the main event loop: the store belongs to the application, which may be
 * writing there itself. */
typedef struct {
    const char   *app_name;
    const json_t *wanted;
    const char   *status; /* answer status for the page */
    char          message[WEB_MESSAGE_MAX];
} app_settings_command_t;

static void change_app_settings(void *argument)
{
    app_settings_command_t *command = argument;
    char                   *manifest = app_store_read_manifest(STORAGE_APPS_ROOT, command->app_name);
    const char             *problem = NULL;
    if (!json_is_object(command->wanted) || manifest == NULL) {
        command->status = "400 Bad Request";
        snprintf(command->message, sizeof command->message, "Invalid request.");
    } else if (!are_acceptable(manifest, command->wanted, &problem)) {
        command->status = "400 Bad Request";
        snprintf(command->message, sizeof command->message, "Invalid value: %s.", problem);
    } else {
        bool    changed;
        int32_t result = web_app_settings_save(manifest, command->app_name, command->wanted, &changed);
        if (changed) {
            ESP_LOGI(TAG, "settings of \"%s\" changed", command->app_name);
            app_delivery_t changed = { .kind = APP_DELIVERY_SETTINGS };
            poller_hurry(command->app_name);
            host_deliver(command->app_name, &changed);
        }
        if (result == HOST_OK) {
            command->status = "200 OK";
            snprintf(command->message, sizeof command->message, "Saved.");
        } else if (result == HOST_ERR_NO_SPACE) {
            command->status = "507 Insufficient Storage";
            snprintf(command->message, sizeof command->message, "Not enough storage.");
        } else {
            command->status = "500 Internal Server Error";
            snprintf(command->message, sizeof command->message, "Storage error.");
        }
    }
    free(manifest);
}

static esp_err_t handle_settings(httpd_req_t *request)
{
    char app_name[APP_NAME_BUFFER];
    if (!asked_app(request, app_name)) {
        return web_send_message(request, "404 Not Found", "error", "App not found.");
    }
    char   *body = web_read_body_alloc(request, SETTINGS_BODY_MAX);
    json_t *wanted = body != NULL ? json_parse(body) : NULL;
    free(body);
    app_settings_command_t command = { .app_name = app_name, .wanted = wanted };
    bool                   is_asked = events_call(change_app_settings, &command);
    json_free(wanted);
    if (!is_asked) {
        return web_send_message(request, "503 Service Unavailable", "error", "Device busy.");
    }
    return web_send_message(request, command.status, strcmp(command.status, "200 OK") == 0 ? "ok" : "error",
                            command.message);
}

/* Runs in the main event loop, which owns the menu's order. */
#define ORDER_BODY_MAX 1024
/* {"order":[]} is 12 bytes; each name costs a quote, its bytes, a quote and a comma. */
_Static_assert(ORDER_BODY_MAX >= 12 + LAUNCHER_INSTALLED_MAX * (APP_NAME_MAX + 3),
               "the order body holds every installed application's name");

typedef struct {
    const json_t *wanted;
    const char   *status; /* answer status for the page */
    char          message[WEB_MESSAGE_MAX];
} order_command_t;

static void apply_order(void *argument)
{
    order_command_t *command = argument;
    const json_t    *list = json_get(command->wanted, "order");
    const char      *names[LAUNCHER_INSTALLED_MAX];
    int              count = 0;
    bool             is_list = json_is_array(list);
    const json_t    *item;
    if (is_list) {
        json_for_each(item, list)
        {
            if (!json_is_string(item)) {
                is_list = false;
                break;
            }
            if (count < LAUNCHER_INSTALLED_MAX) {
                names[count] = item->text;
            }
            count++;
        }
    }
    if (!is_list) {
        command->status = "400 Bad Request";
        snprintf(command->message, sizeof command->message, "Invalid request.");
        return;
    }
    if (count > LAUNCHER_INSTALLED_MAX) {
        command->status = "400 Bad Request";
        snprintf(command->message, sizeof command->message, "Invalid order.");
        return;
    }
    switch (host_set_menu_order(names, count)) {
    case LAUNCHER_ORDER_KEPT:
        command->status = "200 OK";
        snprintf(command->message, sizeof command->message, "Saved.");
        break;
    case LAUNCHER_ORDER_NOT_A_SET:
        command->status = "400 Bad Request";
        snprintf(command->message, sizeof command->message, "Invalid order.");
        break;
    case LAUNCHER_ORDER_NOT_SAVED:
        command->status = "500 Internal Server Error";
        snprintf(command->message, sizeof command->message, "Storage error.");
        break;
    case LAUNCHER_ORDER_MOVING:
        command->status = "503 Service Unavailable";
        snprintf(command->message, sizeof command->message, "Device busy.");
        break;
    }
}

static esp_err_t handle_order(httpd_req_t *request)
{
    char   *body = web_read_body_alloc(request, ORDER_BODY_MAX);
    json_t *json = body != NULL ? json_parse(body) : NULL;
    free(body);
    if (json == NULL || !json_is_object(json)) {
        json_free(json);
        return web_send_message(request, "400 Bad Request", "error", "Invalid request.");
    }
    order_command_t command = { .wanted = json };
    bool            answered = events_call(apply_order, &command);
    json_free(json);
    if (!answered) {
        return web_send_message(request, "503 Service Unavailable", "error", "Device busy.");
    }
    return web_send_message(request, command.status, strcmp(command.status, "200 OK") == 0 ? "ok" : "error",
                            command.message);
}

/* Removed applications */

#define REMOVED_LISTED_MAX 16

static esp_err_t handle_removed(httpd_req_t *request)
{
    char    names[REMOVED_LISTED_MAX][APP_NAME_MAX + 1];
    int     count = app_kv_orphaned(names, REMOVED_LISTED_MAX);
    json_t *list = json_new_array();
    for (int i = 0; i < count; i++) {
        json_array_add(list, json_new_string(names[i]));
    }
    return web_send_json(request, "200 OK", list);
}

/* Glyph packs (letters beyond ASCII) */

static esp_err_t handle_glyphs(httpd_req_t *request)
{
    glyphs_pack_t packs[GLYPHS_PACKS_MAX];
    int           count = glyphs_list(packs);
    json_t       *list = json_new_array();
    for (int i = 0; i < count; i++) {
        json_t *pack = json_new_object();
        json_add_string(pack, "name", packs[i].name);
        json_add_number(pack, "bytes", (int64_t)packs[i].bytes);
        json_array_add(list, pack);
    }
    json_t *json = json_new_object();
    json_add_item(json, "packs", list);
    json_add_number(json, "free", (int64_t)glyphs_free_bytes());
    return web_send_json(request, "200 OK", json);
}

typedef struct {
    const uint8_t *pack; /* pack to install; NULL: remove `name` */
    size_t         size;
    const char    *name;
    bool           is_done;
} glyphs_command_t;

/* Main event loop: it owns the fonts. */
static void change_glyphs(void *argument)
{
    glyphs_command_t *command = argument;
    command->is_done = command->pack != NULL ? glyphs_install(command->pack, command->size)
                                             : glyphs_remove(command->name);
    host_redraw(true);
}

/* POST /api/glyphs; the body is a pack as tools/perinkpheral glyph-packs makes it. */
static esp_err_t handle_glyphs_install(httpd_req_t *request)
{
    if (request->content_len < 1 || request->content_len > GLYPHS_PACK_MAX_BYTES) {
        return web_send_message(request, "400 Bad Request", "error", "Invalid pack.");
    }
    uint8_t *pack = malloc(request->content_len);
    if (pack == NULL) {
        return web_send_message(request, "503 Service Unavailable", "error", FETCH_NO_MEMORY);
    }
    size_t received = 0;
    while (received < request->content_len) {
        int count = httpd_req_recv(request, (char *)pack + received, request->content_len - received);
        if (count <= 0) {
            free(pack);
            return ESP_FAIL;
        }
        received += (size_t)count;
    }
    glyphs_command_t command = { .pack = pack, .size = received };
    bool             is_asked = events_call(change_glyphs, &command);
    free(pack);
    if (!is_asked) {
        return web_send_message(request, "503 Service Unavailable", "error", "Device busy.");
    }
    return command.is_done ? web_send_message(request, "200 OK", "ok", "Installed.")
                           : web_send_message(request, "400 Bad Request", "error", "Invalid pack.");
}

static esp_err_t handle_glyphs_remove(httpd_req_t *request)
{
    char name[GFX_PACK_NAME_MAX + 1] = "";
    web_query_value(request, "name", name, sizeof name);
    glyphs_command_t command = { .name = name };
    if (!events_call(change_glyphs, &command)) {
        return web_send_message(request, "503 Service Unavailable", "error", "Device busy.");
    }
    return command.is_done ? web_send_message(request, "200 OK", "ok", "Removed.")
                           : web_send_message(request, "404 Not Found", "error", "Not installed.");
}

/* Catalog sources */

static esp_err_t handle_sources(httpd_req_t *request)
{
    char *sources = malloc(CATALOG_SOURCES_TEXT_MAX);
    if (sources == NULL) {
        return httpd_resp_send_500(request);
    }
    settings_load_sources(sources, CATALOG_SOURCES_TEXT_MAX);
    json_t *json = web_sources_json(sources);
    free(sources);
    if (json == NULL) {
        return httpd_resp_send_500(request);
    }
    return web_send_json(request, "200 OK", json);
}

static esp_err_t handle_set_sources(httpd_req_t *request)
{
    char   *body = web_read_body_alloc(request, BODY_MAX);
    json_t *json = body != NULL ? json_parse(body) : NULL;
    free(body);
    const json_t *list = json_get(json, "sources");
    char         *sources = calloc(1, CATALOG_SOURCES_TEXT_MAX + 1);
    bool          fits = json_is_array(list) && sources != NULL;
    size_t        used = 0;
    const json_t *source;
    json_for_each(source, list)
    {
        size_t length = json_is_string(source) ? strlen(source->text) : 0;
        fits = fits && length > 0 && used + length + 1 <= CATALOG_SOURCES_TEXT_MAX;
        /* The official source is always present and is not stored with the others. */
        bool is_official = fits && strcmp(source->text, CATALOG_OFFICIAL_SOURCE) == 0;
        if (fits && !is_official) {
            memcpy(sources + used, source->text, length);
            sources[used + length] = '\n';
            used += length + 1;
        }
    }
    esp_err_t result;
    if (fits && catalog_source_count(sources) > CATALOG_ADDED_SOURCES_MAX) {
        result = web_send_message(request, "400 Bad Request", "error", "Too many sources.");
    } else if (!fits || !catalog_sources_are_valid(sources)) {
        result = web_send_message(request, "400 Bad Request", "error", "Invalid source URL.");
    } else if (settings_save_sources(sources) != ESP_OK) {
        result = web_send_message(request, "500 Internal Server Error", "error", "Storage error.");
    } else {
        result = web_send_message(request, "200 OK", "ok", "Saved.");
    }
    json_free(json);
    free(sources);
    return result;
}

/* Resolves the source number named by the request to its address. */
static bool asked_source(httpd_req_t *request, char source[CATALOG_SOURCE_URL_MAX + 1], int *source_index)
{
    char number[INT32_TEXT_BYTES];
    if (!web_query_value(request, "source", number, sizeof number)) {
        return false;
    }
    char *sources = malloc(CATALOG_SOURCES_TEXT_MAX);
    if (sources == NULL) {
        return false;
    }
    settings_load_sources(sources, CATALOG_SOURCES_TEXT_MAX);
    int  index = atoi(number);
    bool found = catalog_source_at(sources, index, source, CATALOG_SOURCE_URL_MAX + 1);
    if (found && source_index != NULL) {
        *source_index = index;
    }
    free(sources);
    return found;
}

/* The index of a source is passed to the page as it arrives: the device does not parse
 * it and it may exceed the available memory. */
typedef struct {
    httpd_req_t *request;
    bool         has_started;
} passing_t;

static bool pass_on(void *context, const uint8_t *piece, size_t length)
{
    passing_t *passing = context;
    if (!passing->has_started) {
        httpd_resp_set_type(passing->request, "application/json");
        passing->has_started = true;
    }
    return httpd_resp_send_chunk(passing->request, (const char *)piece, (ssize_t)length) == ESP_OK;
}

static esp_err_t handle_catalog(httpd_req_t *request)
{
    char source[CATALOG_SOURCE_URL_MAX + 1], url[CATALOG_URL_MAX + 1];
    if (!asked_source(request, source, NULL) ||
        !catalog_url(source, NULL, CATALOG_INDEX_FILE, url, sizeof url)) {
        return web_send_message(request, "404 Not Found", "error", "Source not found.");
    }
    passing_t passing = { request, false };
    int       http_status;
    bool      is_whole = poller_fetch(url, CATALOG_INDEX_MAX_BYTES, pass_on, &passing, &http_status);
    if (!passing.has_started) {
        if (http_status == HOST_FAILED_NO_MEMORY) {
            return web_send_message(request, "503 Service Unavailable", "error", FETCH_NO_MEMORY);
        }
        char message[WEB_MESSAGE_MAX];
        snprintf(message, sizeof message, "Source unavailable (HTTP %d).", http_status);
        return web_send_message(request, "502 Bad Gateway", "error", message);
    }
    /* Cut short after the start was sent: closing without the last chunk is how the page
     * learns of it. */
    return is_whole ? httpd_resp_send_chunk(request, NULL, 0) : ESP_FAIL;
}

typedef struct {
    const char *app_name;
    bool        forgets; /* also delete what it stored */
    bool        is_done;
} remove_command_t;

static void remove_command(void *argument)
{
    remove_command_t *command = argument;
    host_close_app(command->app_name);
    command->is_done = launcher_remove(command->app_name, command->forgets);
    host_reload_apps();
}

static const char *confirm_system_install(void)
{
    host_answer_t answer = host_confirm_on_device(word(WORD_INSTALL), word(WORD_INSTALL_SYSTEM_APP),
                                                  GFX_ICON_GEAR, word(WORD_INSTALL));
    return answer == HOST_ANSWER_CONFIRMED ? NULL
           : answer == HOST_ANSWER_BUSY    ? "Device busy."
                                           : "Not confirmed.";
}

static esp_err_t handle_install(httpd_req_t *request)
{
    char app_name[APP_NAME_BUFFER], source[CATALOG_SOURCE_URL_MAX + 1];
    int  source_index;
    if (!asked_source(request, source, &source_index) ||
        !web_query_value(request, "app", app_name, sizeof app_name) ||
        !app_manifest_is_valid_name(app_name)) {
        return web_send_message(request, "400 Bad Request", "error", "Invalid request.");
    }
    char   *body = web_read_body_alloc(request, BODY_MAX);
    json_t *json = body != NULL ? json_parse(body) : NULL;
    free(body);
    const json_t *files = json_get(json, "files"), *version = json_get(json, "version");
    const json_t *authorities = json_get(json, "approved_authorities");
    if (!app_install_files_are_valid(files) || (version != NULL && !json_is_string(version)) ||
        (authorities != NULL && (!json_is_number(authorities) || authorities->number < 0 ||
                                 authorities->number > MANIFEST_CERTIFICATES_MAX))) {
        json_free(json);
        return web_send_message(request, "400 Bad Request", "error", "Invalid request.");
    }
    app_install_options_t options = {
        .version = version != NULL ? version->text : NULL,
        .confirm_system = confirm_system_install,
        .approved_authorities = authorities != NULL ? (int)authorities->number : 0,
    };
    const char *problem = app_install_run(source, source_index, app_name, files, &options);
    json_free(json);
    if (problem != NULL) {
        bool        conflict = strcmp(problem, "Not enough storage.") == 0 ||
                               strcmp(problem, "Update Perinkpheral OS.") == 0 ||
                               strcmp(problem, "Update the app.") == 0;
        const char *status = strcmp(problem, "Not enough memory.") == 0 ||
                                     strcmp(problem, "Device busy.") == 0
                                 ? "503 Service Unavailable"
                             : strcmp(problem, "Storage error.") == 0 ? "500 Internal Server Error"
                             : conflict                               ? "409 Conflict"
                             : strcmp(problem, "Not confirmed.") == 0 ? "403 Forbidden"
                                                                      : "502 Bad Gateway";
        return web_send_message(request, status, "error", problem);
    }
    return web_send_message(request, "200 OK", "ok", "Installed.");
}

/* What the application stored, settings included, stays unless the user asks otherwise,
 * so a reinstalled application needs no new setup. */
static esp_err_t handle_remove(httpd_req_t *request)
{
    char app_name[APP_NAME_BUFFER], forget[INT32_TEXT_BYTES] = "";
    if (!asked_app(request, app_name)) {
        return web_send_message(request, "404 Not Found", "error", "App not found.");
    }
    web_query_value(request, "forget", forget, sizeof forget);
    if (!app_install_begin(NULL)) {
        return web_send_message(request, "503 Service Unavailable", "error", "Device busy.");
    }
    remove_command_t command = { .app_name = app_name, .forgets = strcmp(forget, "1") == 0 };
    bool             answered = events_call(remove_command, &command);
    app_install_end();
    if (!answered) {
        return web_send_message(request, "503 Service Unavailable", "error", "Device busy.");
    }
    if (!command.is_done) {
        return web_send_message(request, "500 Internal Server Error", "error", "Storage error.");
    }
    ESP_LOGI(TAG, "\"%s\" removed", app_name);
    return web_send_message(request, "200 OK", "ok", "Removed.");
}

const web_route_t WEB_APPS_ROUTES[] = {
    { "/api/apps", HTTP_GET, handle_list, MEMORY_FOR_A_PAGE, WEB_OWN_PAGE, WEB_AT_ONCE },
    { "/api/apps/settings", HTTP_POST, handle_settings, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_AT_ONCE },
    { "/api/apps/order", HTTP_POST, handle_order, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_AT_ONCE },
    { "/api/apps/removed", HTTP_GET, handle_removed, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_AT_ONCE },
    { "/api/glyphs", HTTP_GET, handle_glyphs, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_AT_ONCE },
    { "/api/glyphs", HTTP_POST, handle_glyphs_install, MEMORY_FOR_A_GLYPH_PACK, WEB_OWN_PAGE, WEB_AT_ONCE },
    { "/api/glyphs/remove", HTTP_POST, handle_glyphs_remove, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_AT_ONCE },
    { "/api/apps/remove", HTTP_POST, handle_remove, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_AT_ONCE },
    { "/api/apps/install", HTTP_POST, handle_install, MEMORY_FOR_A_SESSION, WEB_OWN_PAGE, WEB_WAITS },
    { "/api/catalog", HTTP_GET, handle_catalog, MEMORY_FOR_A_SESSION, WEB_OWN_PAGE, WEB_WAITS },
    { "/api/sources", HTTP_GET, handle_sources, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_AT_ONCE },
    { "/api/sources", HTTP_POST, handle_set_sources, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_AT_ONCE },
};
const size_t WEB_APPS_ROUTE_COUNT = WEB_ROUTE_COUNT(WEB_APPS_ROUTES);
