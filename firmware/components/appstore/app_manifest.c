/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "app_manifest.h"
#include "app_abi.h"
#include "app_manifest_parts.h"

/* A limit as the text of its number, for the messages that state it. */
#define LIMIT_TEXT_(value) #value
#define LIMIT_TEXT(value)  LIMIT_TEXT_(value)
#define SETTINGS_MAX_TEXT  LIMIT_TEXT(APP_SETTINGS_MAX)

_Static_assert(MANIFEST_PICK_PATHS_MAX == JSON_PICK_PATHS_MAX && MANIFEST_PICK_PATH_MAX == JSON_PICK_PATH_MAX,
               "a manifest names as many paths, as long, as the picker takes");

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "json_tree.h"
#include "host_api.h"
#include "units.h"
#include "app_duration.h"

static bool is_name_character(char character)
{
    return (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') ||
           character == '-' || character == '_';
}

bool app_manifest_is_valid_name(const char *name)
{
    if (name[0] == '\0') {
        return false;
    }
    for (const char *character = name; *character != '\0'; character++) {
        if (!is_name_character(*character)) {
            return false;
        }
    }
    return true;
}

/* False when the field is there but is not a string that fits. A missing field leaves `value`
 * empty. */
static bool read_string(const json_t *root, const char *field, char *value, size_t value_size)
{
    value[0] = '\0';
    const json_t *item = json_get(root, field);
    if (item == NULL) {
        return true;
    }
    if (!json_is_string(item) || strlen(item->text) >= value_size) {
        return false;
    }
    strcpy(value, item->text);
    return true;
}

/* Headers of a poll: an object of strings. A poll without the field has none. */
static bool read_headers(const json_t *headers, app_poll_t *poll)
{
    poll->header_count = 0;
    if (headers == NULL) {
        return true;
    }
    if (!json_is_object(headers) || json_count(headers) > APP_HEADERS_MAX) {
        return false;
    }
    const json_t *header;
    json_for_each(header, headers)
    {
        app_header_t *parsed = &poll->headers[poll->header_count];
        if (!json_is_string(header) || header->name[0] == '\0' ||
            strlen(header->name) > APP_HEADER_NAME_MAX || strlen(header->text) > APP_HEADER_VALUE_MAX) {
            return false;
        }
        strcpy(parsed->name, header->name);
        strcpy(parsed->value, header->text);
        poll->header_count++;
    }
    return true;
}

static bool read_pick(const json_t *pick, app_poll_t *poll)
{
    poll->pick_count = 0;
    if (pick == NULL) {
        return true;
    }
    if (!json_is_array(pick) || json_count(pick) > JSON_PICK_PATHS_MAX) {
        return false;
    }
    const json_t *path;
    json_for_each(path, pick)
    {
        if (!json_is_string(path) || !json_pick_path_is_valid(path->text)) {
            return false;
        }
        strcpy(poll->pick[poll->pick_count++], path->text);
    }
    return true;
}

/* The page that sets the application up from a browser: a browser takes a secret from it, so https
 * only. */
static bool is_companion_url(const json_t *companion)
{
    static const char SCHEME[] = "https://";
    if (!json_is_string(companion)) {
        return false;
    }
    const char *url = companion->text;
    size_t      length = strlen(url);
    if (length <= sizeof SCHEME - 1 || length > APP_URL_MAX || !manifest_starts_with(url, SCHEME)) {
        return false;
    }
    for (const char *at = url; *at != '\0'; at++) {
        if (*at <= ' ' || *at > '~' || *at == '"' || *at == '<' || *at == '>' || *at == '\\') {
            return false;
        }
    }
    const char *host = url + sizeof SCHEME - 1;
    size_t      host_length = strcspn(host, ":/?#");
    if (host_length == 0 || host[0] == '-' || host[host_length - 1] == '-') {
        return false;
    }
    for (size_t index = 0; index < host_length; index++) {
        char character = host[index];
        if (character == '.') {
            if (index == 0 || index + 1 == host_length || host[index - 1] == '-' || host[index + 1] == '-' ||
                host[index + 1] == '.') {
                return false;
            }
        } else if (!((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
                     (character >= '0' && character <= '9') || character == '-')) {
            return false;
        }
    }
    if (host_length > 253) {
        return false;
    }
    size_t label_start = 0, labels = 0;
    bool   numeric_last = false, ipv4 = true;
    for (size_t index = 0; index <= host_length; index++) {
        if (index < host_length && host[index] != '.') {
            continue;
        }
        size_t label_length = index - label_start;
        if (label_length > 63) {
            return false;
        }
        unsigned number = 0;
        numeric_last = true;
        for (size_t digit = label_start; digit < index; digit++) {
            if (host[digit] < '0' || host[digit] > '9') {
                numeric_last = false;
                break;
            }
            if (number <= 255) {
                number = number * 10 + (unsigned)(host[digit] - '0');
            }
        }
        ipv4 = ipv4 && numeric_last && number <= 255 && (label_length == 1 || host[label_start] != '0');
        labels++;
        label_start = index + 1;
    }
    const char *last_label = host;
    for (size_t index = 0; index < host_length; index++) {
        if (host[index] == '.') {
            last_label = host + index + 1;
        }
    }
    if (host + host_length - last_label > 2 && last_label[0] == '0' &&
        (last_label[1] == 'x' || last_label[1] == 'X')) {
        bool hexadecimal = true;
        for (const char *digit = last_label + 2; digit < host + host_length; digit++) {
            hexadecimal = hexadecimal &&
                          ((*digit >= '0' && *digit <= '9') || (*digit >= 'a' && *digit <= 'f') ||
                           (*digit >= 'A' && *digit <= 'F'));
        }
        numeric_last = numeric_last || hexadecimal;
    }
    if (numeric_last && (!ipv4 || labels != 4)) {
        return false;
    }
    return manifest_is_link_value(url);
}

uint32_t app_manifest_interval_seconds(const char *text)
{
    int32_t seconds = app_duration_seconds(text, APP_POLL_EVERY_MAX_S);
    return seconds < 0 ? 0 : (uint32_t)seconds;
}

/* "{{key}}" and nothing else before `rest`: the key, when it is a setting of type "url" (the
 * server the user named) or "link" (the whole address, nothing after it). */
static bool starts_with_server_setting(const json_t *settings, const char *text, const char **rest)
{
    if (!manifest_starts_with(text, "{{")) {
        return false;
    }
    const char *key = text + 2;
    const char *closing = strstr(key, "}}");
    int type = closing != NULL ? manifest_address_setting(settings, key, (size_t)(closing - key)) : -1;
    if (type < 0 || (type == APP_SETTING_LINK && closing[2] != '\0')) {
        return false;
    }
    *rest = closing + 2;
    return true;
}

/* A poll goes to a server the manifest names, or to the one the user named in a setting made for
 * it. */
static bool is_prefix(const json_t *prefix)
{
    if (!json_is_string(prefix) || prefix->text[0] == '\0' ||
        strlen(prefix->text) > MANIFEST_EACH_PREFIX_MAX) {
        return false;
    }
    for (const char *at = prefix->text; *at != '\0'; at++) {
        if (*at <= ' ' || *at > '~') {
            return false;
        }
    }
    return true;
}

/* These counters travel with every listed application or scheduled poll. */
_Static_assert(APP_POLLS_MAX <= UINT8_MAX && MANIFEST_CERTIFICATES_MAX <= UINT8_MAX &&
                   JSON_PICK_PATHS_MAX <= UINT8_MAX,
               "manifest counters fit their stored representation");

static int read_format(const json_t *object, int inherited)
{
    const json_t *f = json_get(object, "format");
    if (!f) {
        return inherited;
    }
    if (json_is_string(f)) {
        if (!strcmp(f->text, "raw")) {
            return 3;
        }
        if (!strcmp(f->text, "json")) {
            return HOST_FORMAT_JSON;
        }
        if (!strcmp(f->text, "xml")) {
            return HOST_FORMAT_XML;
        }
    }
    return -1;
}
static bool read_poll(const json_t *poll, const json_t *settings, app_poll_t *parsed, int inherited)
{
    if (!json_is_object(poll)) {
        return false;
    }
    const char *after_server;
    /* A refresh poll has no "url": the application makes its own requests when the poll is due. It
     * has a pace and nothing that describes a request. */
    bool is_refresh = json_get(poll, "url") == NULL;
    if (is_refresh) {
        static const char *const REQUEST_FIELDS[] = { "method", "body",   "headers", "pick",
                                                      "each",   "prefix", "format" };
        for (size_t i = 0; i < sizeof REQUEST_FIELDS / sizeof REQUEST_FIELDS[0]; i++) {
            if (json_get(poll, REQUEST_FIELDS[i]) != NULL) {
                return false;
            }
        }
        parsed->url[0] = '\0';
    } else if (!read_string(poll, "url", parsed->url, sizeof parsed->url) ||
               !(manifest_starts_with(parsed->url, "http://") ||
                 manifest_starts_with(parsed->url, "https://") ||
                 starts_with_server_setting(settings, parsed->url, &after_server))) {
        return false;
    }
    const json_t *manual = json_get(poll, "manual");
    if (manual != NULL && !json_is_bool(manual)) {
        return false;
    }
    parsed->manual = json_is_true(manual);
    parsed->every_s = 0;
    const json_t *every = json_get(poll, "every");
    parsed->every_key[0] = '\0';
    if (every == NULL && parsed->manual) {
        /* A manual poll has no ordinary deadline. */
    } else if (json_is_string(every)) {
        /* "{{key}}": the pace is the user's choice in that setting; its default, or a quarter of an
         * hour, until one is made. */
        const char   *text = every->text;
        size_t        length = strlen(text);
        const json_t *setting;
        bool          is_found = false;
        if (length < 5 || length - 4 > APP_SETTING_KEY_MAX || !manifest_starts_with(text, "{{") ||
            strcmp(text + length - 2, "}}") != 0) {
            return false;
        }
        memcpy(parsed->every_key, text + 2, length - 4);
        parsed->every_key[length - 4] = '\0';
        parsed->every_s = APP_POLL_EVERY_UNSET_S;
        json_for_each(setting, settings)
        {
            const json_t *key = json_get(setting, "key");
            if (!json_is_string(key) || strcmp(key->text, parsed->every_key) != 0) {
                continue;
            }
            is_found = true;
            const json_t *preset = json_get(setting, "default");
            uint32_t      pace = json_is_string(preset) ? app_manifest_interval_seconds(preset->text) : 0;
            if (preset != NULL && pace < APP_POLL_EVERY_MIN_S) {
                return false;
            }
            if (preset != NULL) {
                parsed->every_s = pace;
            }
            const json_t *option;
            json_for_each(option, json_get(setting, "options"))
            {
                if (!json_is_string(option) ||
                    app_manifest_interval_seconds(option->text) < APP_POLL_EVERY_MIN_S) {
                    return false;
                }
            }
        }
        if (!is_found) {
            return false;
        }
    } else if (!json_is_number(every) || !every->is_whole || every->number < APP_POLL_EVERY_MIN_S ||
               every->number > APP_POLL_EVERY_MAX_S) {
        return false;
    } else {
        parsed->every_s = (uint32_t)every->number;
    }
    /* "each": one request for every item of a list setting. */
    const json_t *each = json_get(poll, "each");
    parsed->each_key[0] = '\0';
    if (each != NULL) {
        bool          is_list = false;
        const json_t *setting;
        json_for_each(setting, settings)
        {
            const json_t *key = json_get(setting, "key");
            const json_t *type = json_get(setting, "type");
            is_list = is_list || (json_is_string(each) && json_is_string(key) && json_is_string(type) &&
                                  strcmp(key->text, each->text) == 0 && strcmp(type->text, "list") == 0);
        }
        if (!is_list) {
            return false;
        }
        strcpy(parsed->each_key, each->text);
    }
    /* "prefix": of a poll over a list, printable and without spaces. */
    const json_t *prefix = json_get(poll, "prefix");
    parsed->each_prefix[0] = '\0';
    parsed->each_other_count = 0;
    if (prefix != NULL) {
        if (each == NULL || !is_prefix(prefix)) {
            return false;
        }
        strcpy(parsed->each_prefix, prefix->text);
    }
    static const char *const METHODS[] = { "GET",   "POST", "PUT",      "DELETE",
                                           "PATCH", "HEAD", "PROPFIND", "REPORT" };
    _Static_assert(sizeof METHODS / sizeof METHODS[0] == HOST_HTTP_METHOD_LAST + 1,
                   "poll methods match http_send");
    parsed->method = HOST_HTTP_GET;
    const json_t *method = json_get(poll, "method");
    if (method != NULL) {
        if (!json_is_string(method)) {
            return false;
        }
        int index = 0;
        while (index <= HOST_HTTP_METHOD_LAST && strcmp(method->text, METHODS[index]) != 0) {
            index++;
        }
        if (index > HOST_HTTP_METHOD_LAST) {
            return false;
        }
        parsed->method = index;
    }
    if (!read_string(poll, "body", parsed->body, sizeof parsed->body) ||
        (json_get(poll, "body") != NULL &&
         (parsed->method == HOST_HTTP_GET || parsed->method == HOST_HTTP_HEAD))) {
        return false;
    }
    if (inherited < 0) {
        return false;
    }
    int format = read_format(poll, inherited);
    if (format < 0) {
        return false;
    }
    parsed->response_format = (uint8_t)format;
    return read_headers(json_get(poll, "headers"), parsed) && read_pick(json_get(poll, "pick"), parsed) &&
           !((format == HOST_FORMAT_XML || format == 3) && parsed->pick_count);
}

static bool are_valid_hosts(const json_t *hosts, const json_t *settings)
{
    if (hosts == NULL) {
        return true;
    }
    if (!json_is_array(hosts) || json_count(hosts) > APP_HOSTS_MAX) {
        return false;
    }
    const json_t *host;
    json_for_each(host, hosts)
    {
        if (!manifest_is_text_of(host, 1, APP_HOST_MAX)) {
            return false;
        }
        /* "{{server}}": wherever the user said the server is. */
        const char *rest;
        if (manifest_starts_with(host->text, "{{") &&
            !(starts_with_server_setting(settings, host->text, &rest) && rest[0] == '\0')) {
            return false;
        }
    }
    return true;
}

/* The intents an application may subscribe to, by their manifest names. */
static const struct {
    const char *name;
    int         intent;
} INTENTS[] = {
    { "time_changed", HOST_INTENT_TIME_CHANGED },
    { "network_up", HOST_INTENT_NETWORK_UP },
    { "started", HOST_INTENT_STARTED },
};

/* "certificates": files of the package, by names a file may have. Their content is examined when a
 * request needs them. */
static bool is_certificate_file(const char *name)
{
    size_t length = strlen(name);
    if (length == 0 || length > MANIFEST_FILE_NAME_MAX || name[0] == '.' || strcmp(name, "app.wasm") == 0 ||
        strcmp(name, "manifest.json") == 0) {
        return false;
    }
    for (const char *at = name; *at != '\0'; at++) {
        bool is_allowed = (*at >= 'a' && *at <= 'z') || (*at >= '0' && *at <= '9') || *at == '.' ||
                          *at == '-' || *at == '_';
        if (!is_allowed) {
            return false;
        }
    }
    return true;
}

static bool read_certificates(const json_t *certificates, uint8_t *count)
{
    *count = 0;
    if (certificates == NULL) {
        return true;
    }
    if (!json_is_array(certificates) || json_count(certificates) > MANIFEST_CERTIFICATES_MAX) {
        return false;
    }
    const json_t *file;
    json_for_each(file, certificates)
    {
        if (!json_is_string(file) || !is_certificate_file(file->text)) {
            return false;
        }
        (*count)++;
    }
    return true;
}

int app_manifest_certificates(const char *json, char files[][MANIFEST_FILE_NAME_MAX + 1], int capacity)
{
    json_t *root = json_parse(json);
    if (root == NULL) {
        return -1; /* not even out of memory may pass for "none" */
    }
    const json_t *certificates = json_get(root, "certificates");
    int           count = 0;
    if (json_is_array(certificates)) {
        const json_t *file;
        json_for_each(file, certificates)
        {
            if (count < capacity && json_is_string(file) && is_certificate_file(file->text)) {
                strcpy(files[count++], file->text);
            }
        }
    }
    json_free(root);
    return count;
}

/* An unknown intent fails the manifest instead of being skipped: the application would wait for an
 * intent that is never delivered. */
static bool read_intents(const json_t *intents, uint32_t *asked)
{
    *asked = 0;
    if (intents == NULL) {
        return true;
    }
    if (!json_is_array(intents)) {
        return false;
    }
    const json_t *intent;
    json_for_each(intent, intents)
    {
        bool is_known = false;
        for (size_t i = 0; json_is_string(intent) && i < sizeof INTENTS / sizeof INTENTS[0]; i++) {
            if (strcmp(intent->text, INTENTS[i].name) == 0) {
                *asked |= 1u << INTENTS[i].intent;
                is_known = true;
            }
        }
        if (!is_known) {
            return false;
        }
    }
    return true;
}

static bool read_icon(const json_t *icon, app_manifest_t *manifest)
{
    manifest->has_icon = false;
    if (icon == NULL) {
        return true;
    }
    if (!json_is_array(icon) || json_count(icon) != APP_ICON_CELLS) {
        return false;
    }
    int           row = 0;
    const json_t *line;
    json_for_each(line, icon)
    {
        if (!manifest_is_text_of(line, APP_ICON_CELLS, APP_ICON_CELLS)) {
            return false;
        }
        uint16_t cells = 0;
        for (int column = 0; column < APP_ICON_CELLS; column++) {
            char cell = line->text[column];
            if (cell != '#' && cell != '.') {
                return false;
            }
            cells = (uint16_t)(cells << 1 | (cell == '#'));
        }
        manifest->icon[row++] = cells;
    }
    manifest->has_icon = true;
    return true;
}

static app_manifest_result_t read_fields(const json_t *root, app_manifest_t *manifest)
{
    if (!json_is_object(root)) {
        return APP_MANIFEST_NOT_JSON;
    }
    if (!read_string(root, "name", manifest->name, sizeof manifest->name) ||
        !app_manifest_is_valid_name(manifest->name)) {
        return APP_MANIFEST_BAD_NAME;
    }
    if (!manifest_is_words_of(json_get(root, "title"), 0, APP_TITLE_MAX) ||
        !read_string(root, "title", manifest->title, sizeof manifest->title) || manifest->title[0] == '\0') {
        return APP_MANIFEST_BAD_TITLE;
    }
    const json_t *description = json_get(root, "description");
    if (description != NULL && !manifest_is_words_of(description, 1, MANIFEST_DESCRIPTION_MAX)) {
        return APP_MANIFEST_BAD_FIELD;
    }
    if (!read_string(root, "version", manifest->version, sizeof manifest->version)) {
        return APP_MANIFEST_BAD_FIELD;
    }
    if (!read_string(root, "author", manifest->author, sizeof manifest->author)) {
        return APP_MANIFEST_BAD_FIELD;
    }
    if (json_get(root, "author") != NULL) {
        size_t length = strlen(manifest->author);
        if (length == 0 || manifest->author[0] == ' ' || manifest->author[length - 1] == ' ') {
            return APP_MANIFEST_BAD_FIELD;
        }
        for (const unsigned char *at = (const unsigned char *)manifest->author; *at; at++) {
            if (*at < 0x20 || *at == 0x7f) {
                return APP_MANIFEST_BAD_FIELD;
            }
        }
    }

    const json_t *companion = json_get(root, "companion");
    if (companion != NULL && !is_companion_url(companion)) {
        return APP_MANIFEST_BAD_FIELD;
    }

    const json_t *fullscreen = json_get(root, "fullscreen");
    if (fullscreen != NULL && !json_is_bool(fullscreen)) {
        return APP_MANIFEST_BAD_FIELD;
    }
    manifest->fullscreen = json_is_true(fullscreen);
    const json_t *system = json_get(root, "system");
    if (system != NULL && !json_is_bool(system)) {
        return APP_MANIFEST_BAD_FIELD;
    }
    manifest->system = json_is_true(system);
    const json_t *writes_files = json_get(root, "writes_files");
    if (writes_files != NULL && !json_is_bool(writes_files)) {
        return APP_MANIFEST_BAD_FIELD;
    }
    manifest->writes_files = json_is_true(writes_files);
    const json_t *notification_timeout = json_get(root, "notification_timeout");
    manifest->notification_timeout_s = 0;
    if (notification_timeout != NULL) {
        if (!json_is_number(notification_timeout) || !notification_timeout->is_whole ||
            notification_timeout->number < 1 ||
            notification_timeout->number > APP_NOTIFICATION_TIMEOUT_MAX_S) {
            return APP_MANIFEST_BAD_FIELD;
        }
        manifest->notification_timeout_s = (uint16_t)notification_timeout->number;
    }
    if (!read_certificates(json_get(root, "certificates"), &manifest->certificate_count)) {
        return APP_MANIFEST_BAD_FIELD;
    }

    const json_t *firmware = json_get(root, "firmware");
    manifest->firmware = 0;
    if (firmware != NULL &&
        (!json_is_string(firmware) || !app_version_number(firmware->text, &manifest->firmware))) {
        return APP_MANIFEST_BAD_FIELD;
    }

    const json_t *abi = json_get(root, "abi");
    if (!json_is_number(abi) || !abi->is_whole || abi->number < 0 || abi->number > UINT32_MAX ||
        !app_abi_supported((uint32_t)abi->number)) {
        return APP_MANIFEST_OTHER_ABI;
    }

    manifest->abi = (uint32_t)abi->number;

    if (!read_icon(json_get(root, "icon"), manifest)) {
        return APP_MANIFEST_BAD_FIELD;
    }
    if (!are_valid_hosts(json_get(root, "hosts"), json_get(root, "settings"))) {
        return APP_MANIFEST_BAD_HOSTS;
    }
    if (!manifest_settings_are_valid(json_get(root, "settings"))) {
        return APP_MANIFEST_BAD_SETTING;
    }
    manifest->has_required_settings = false;
    const json_t *declared;
    json_for_each(declared, json_get(root, "settings"))
    {
        manifest->has_required_settings = manifest->has_required_settings ||
                                          json_is_true(json_get(declared, "required"));
    }
    if (!read_intents(json_get(root, "intents"), &manifest->intents)) {
        return APP_MANIFEST_BAD_INTENT;
    }

    const json_t *polls = json_get(root, "polls");
    int           format = read_format(root, 0);
    if (format < 0) {
        return APP_MANIFEST_BAD_POLL;
    }
    manifest->response_format = (uint8_t)format;
    manifest->poll_count = 0;
    manifest->poll_picks = 0;
    manifest->manual_polls = 0;
    manifest->refresh_polls = 0;
    if (polls == NULL) {
        return APP_MANIFEST_OK;
    }
    if (!json_is_array(polls) || json_count(polls) > APP_POLLS_MAX) {
        return APP_MANIFEST_BAD_POLL;
    }
    const json_t *poll;
    /* A parsed poll is a few kilobytes: allocated on the heap, not on the caller's stack. */
    app_poll_t *parsed = malloc(sizeof *parsed);
    if (parsed == NULL) {
        return APP_MANIFEST_BAD_POLL;
    }
    app_manifest_result_t result = APP_MANIFEST_OK;
    json_for_each(poll, polls)
    {
        if (!read_poll(poll, json_get(root, "settings"), parsed, format)) {
            result = APP_MANIFEST_BAD_POLL;
            break;
        }
        manifest->poll_formats[manifest->poll_count] = parsed->response_format;
        if (parsed->pick_count > 0) {
            manifest->poll_picks |= (uint8_t)(1u << manifest->poll_count);
        }
        if (parsed->manual) {
            manifest->manual_polls |= (uint8_t)(1u << manifest->poll_count);
        }
        if (parsed->url[0] == '\0') {
            manifest->refresh_polls |= (uint8_t)(1u << manifest->poll_count);
        }
        strcpy(manifest->poll_every_key[manifest->poll_count], parsed->every_key);
        manifest->poll_every_s[manifest->poll_count++] = parsed->every_s;
    }
    free(parsed);
    return result;
}

/* A zero written as an escape ends a C string in the middle, and the parser gives no length
 * to notice it by: "good\u0000x" would read as "good". No manifest needs one, so the text is
 * refused. */
#define ESCAPED_ZERO "\\u0000"

#define VERSION_PART_MAX 999
#define VERSION_PARTS    3

bool app_version_number(const char *text, uint32_t *number)
{
    uint32_t whole = 0;
    for (int part = 0; part < VERSION_PARTS; part++) {
        if (*text < '0' || *text > '9') {
            return false;
        }
        uint32_t value = 0;
        while (*text >= '0' && *text <= '9') {
            value = value * 10 + (uint32_t)(*text++ - '0');
            if (value > VERSION_PART_MAX) {
                return false;
            }
        }
        whole = whole * (VERSION_PART_MAX + 1) + value;
        if (part < VERSION_PARTS - 1 && *text++ != '.') {
            return false;
        }
    }
    /* A build suffix such as "-0adbfb4" is not part of the version. */
    if (*text != '\0' && *text != '-') {
        return false;
    }
    *number = whole;
    return true;
}

bool app_manifest_runs_on(const app_manifest_t *manifest, const char *firmware_version)
{
    uint32_t own;
    if (manifest->firmware == 0 || firmware_version == NULL || !app_version_number(firmware_version, &own)) {
        return true;
    }
    return own >= manifest->firmware;
}

app_manifest_result_t app_manifest_parse(const char *json, app_manifest_t *manifest)
{
    if (strstr(json, ESCAPED_ZERO) != NULL) {
        return APP_MANIFEST_BAD_FIELD;
    }
    json_t               *root = json_parse(json);
    app_manifest_result_t result = read_fields(root, manifest);
    json_free(root);
    return result;
}

app_manifest_result_t app_manifest_parse_poll(const char *json, int poll, app_poll_t *parsed)
{
    json_t       *root = json_parse(json);
    const json_t *polls = json_get(root, "polls");
    /* NULL for a number that is not there and for no array at all. */
    const json_t         *wanted = poll >= 0 ? json_at(polls, poll) : NULL;
    app_manifest_result_t result = wanted != NULL && read_poll(wanted, json_get(root, "settings"), parsed,
                                                               read_format(root, 0))
                                       ? APP_MANIFEST_OK
                                       : APP_MANIFEST_BAD_POLL;
    /* A poll over a list without a prefix leaves to the others what they claim. */
    if (result == APP_MANIFEST_OK && parsed->each_key[0] != '\0' && parsed->each_prefix[0] == '\0') {
        const json_t *other;
        json_for_each(other, polls)
        {
            const json_t *each = json_get(other, "each");
            const json_t *prefix = json_get(other, "prefix");
            if (other != wanted && json_is_string(each) && strcmp(each->text, parsed->each_key) == 0 &&
                is_prefix(prefix) && parsed->each_other_count < APP_POLLS_MAX) {
                strcpy(parsed->each_others[parsed->each_other_count++], prefix->text);
            }
        }
    }
    json_free(root);
    return result;
}

static bool begins_with(const char *text, const char *start)
{
    return strncmp(text, start, strlen(start)) == 0;
}

bool app_manifest_poll_matches(const app_poll_t *poll, const char *item, const char **value)
{
    *value = item;
    if (poll->each_prefix[0] != '\0') {
        if (!begins_with(item, poll->each_prefix)) {
            return false;
        }
        *value = item + strlen(poll->each_prefix);
        return **value != '\0'; /* the prefix alone names nothing */
    }
    for (int i = 0; i < poll->each_other_count; i++) {
        if (begins_with(item, poll->each_others[i])) {
            return false;
        }
    }
    return true;
}

const char *app_manifest_result_text(app_manifest_result_t result)
{
    switch (result) {
    case APP_MANIFEST_OK:
        return "ok";
    case APP_MANIFEST_NOT_JSON:
        return "not a JSON object";
    case APP_MANIFEST_BAD_NAME:
        return "\"name\" is missing or is not 1-13 of a-z, 0-9, - and _";
    case APP_MANIFEST_BAD_TITLE:
        return "\"title\" is missing, empty or longer than 23";
    case APP_MANIFEST_BAD_FIELD:
        return "a field has the wrong type or is too long";
    case APP_MANIFEST_BAD_HOSTS:
        return "\"hosts\" must be a list of at most 4 host names";
    case APP_MANIFEST_BAD_SETTING:
        return "\"settings\" must be a list of at most " SETTINGS_MAX_TEXT
               ", each with a key, a type (text, secret, number, choice, toggle, place, url, link) and a "
               "title; a place names two number settings as its \"latitude\" and \"longitude\"";
    case APP_MANIFEST_BAD_INTENT:
        return "\"intents\" must be a list of time_changed, network_up, started";
    case APP_MANIFEST_OTHER_ABI:
        return "Update the app.";
    case APP_MANIFEST_BAD_POLL:
        return "\"polls\" has more than 4 entries, one without an \"every\" of 10 seconds to a day "
               "(optional for \"manual\": true), with a \"url\" that is not http(s), with request fields "
               "and no \"url\", or with \"each\" of no list setting";
    }
    return "?";
}

bool app_manifest_id_conflicts(const app_manifest_t *apps, int count, const char *name, uint32_t id)
{
    for (int i = 0; i < count; i++) {
        if (apps[i].id == id && strcmp(apps[i].name, name) != 0) {
            return true;
        }
    }
    return false;
}
