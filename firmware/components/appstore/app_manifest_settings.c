/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
/* What a manifest setting may be and hold: key, type, default, the values a page may store under
 * it. */
#include "app_manifest.h"
#include "app_manifest_parts.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "json_tree.h"
#include "host_api.h"
#include "units.h"
static const char *const SETTING_TYPES[] = {
    [APP_SETTING_TEXT] = "text",     [APP_SETTING_SECRET] = "secret", [APP_SETTING_NUMBER] = "number",
    [APP_SETTING_CHOICE] = "choice", [APP_SETTING_TOGGLE] = "toggle", [APP_SETTING_PLACE] = "place",
    [APP_SETTING_URL] = "url",       [APP_SETTING_LINK] = "link",     [APP_SETTING_LIST] = "list",
};
#define SETTING_TYPE_COUNT ((int)(sizeof SETTING_TYPES / sizeof SETTING_TYPES[0]))

static bool is_printable(const char *text);

/* A kv key: what kv_get and kv_set take. */
static bool is_setting_key(const json_t *key)
{
    if (!manifest_is_text_of(key, 1, APP_SETTING_KEY_MAX)) {
        return false;
    }
    for (const char *character = key->text; *character != '\0'; character++) {
        if (*character < '!' || *character > '~') {
            return false;
        }
    }
    return true;
}

/* The type of a setting, or -1 when the setting is invalid. */
static int setting_type(const json_t *setting)
{
    const json_t *type = json_get(setting, "type");
    const json_t *help = json_get(setting, "help");
    const json_t *hidden = json_get(setting, "hidden");
    const json_t *required = json_get(setting, "required");
    /* A required setting has no default: it is the user's to give. */
    if (required != NULL && (!json_is_bool(required) || json_get(setting, "default") != NULL)) {
        return -1;
    }
    if (!json_is_object(setting) || !json_is_string(type) || (hidden != NULL && !json_is_bool(hidden)) ||
        !is_setting_key(json_get(setting, "key")) ||
        !manifest_is_words_of(json_get(setting, "title"), 1, APP_SETTING_TITLE_MAX) ||
        (help != NULL && !manifest_is_words_of(help, 0, APP_SETTING_HELP_MAX))) {
        return -1;
    }
    for (int known = 0; known < SETTING_TYPE_COUNT; known++) {
        if (strcmp(type->text, SETTING_TYPES[known]) != 0) {
            continue;
        }
        const json_t *options = json_get(setting, "options");
        if (known == APP_SETTING_PLACE && (!is_setting_key(json_get(setting, "latitude")) ||
                                           !is_setting_key(json_get(setting, "longitude")))) {
            return -1;
        }
        if (known != APP_SETTING_CHOICE) {
            return options == NULL ? known : -1;
        }
        int count = json_is_array(options) ? json_count(options) : 0;
        if (count < 1 || count > APP_SETTING_OPTIONS_MAX) {
            return -1;
        }
        const json_t *option;
        json_for_each(option, options)
        {
            if (!manifest_is_text_of(option, 1, APP_SETTING_OPTION_MAX) || !is_printable(option->text)) {
                return -1;
            }
        }
        return known;
    }
    return -1;
}

static bool matches_type(const json_t *setting, int type, const char *value);

/* The type of the setting with this key when it is a user address (a server, "url", or a whole
 * link) and -1 otherwise. */
int manifest_address_setting(const json_t *settings, const char *key, size_t key_length)
{
    const json_t *setting;
    json_for_each(setting, settings)
    {
        int type = setting_type(setting);
        if (type != APP_SETTING_URL && type != APP_SETTING_LINK) {
            continue;
        }
        const char *its_key = json_get(setting, "key")->text;
        if (strlen(its_key) == key_length && memcmp(its_key, key, key_length) == 0) {
            return type;
        }
    }
    return -1;
}

/* What the page shows while nothing is set; the application must mean the same when its store is
 * empty. A secret has none, and a place is not a place without its numbers. */
static bool is_list_value(const char *value);

static bool has_valid_default(const json_t *setting, int type)
{
    const json_t *value = json_get(setting, "default");
    if (value == NULL) {
        return true;
    }
    if (type == APP_SETTING_LIST) {
        /* A list's is a list of items. */
        if (!json_is_array(value) || json_count(value) < 1) {
            return false;
        }
        const json_t *item;
        size_t        stored = 0; /* items a line apart, as the store keeps them */
        json_for_each(item, value)
        {
            if (!json_is_string(item) || !is_list_value(item->text) || strchr(item->text, '\n') != NULL) {
                return false;
            }
            stored += (stored > 0 ? 1 : 0) + strlen(item->text);
        }
        return stored <= APP_SETTING_VALUE_MAX;
    }
    return type != APP_SETTING_SECRET && type != APP_SETTING_PLACE &&
           manifest_is_text_of(value, 1, APP_SETTING_VALUE_MAX) && is_printable(value->text) &&
           matches_type(setting, type, value->text);
}

/* Whether the settings have a number under the key that `named` holds. */
static bool has_number_setting(const json_t *settings, const json_t *named)
{
    const json_t *setting;
    json_for_each(setting, settings)
    {
        if (setting_type(setting) == APP_SETTING_NUMBER &&
            strcmp(json_get(setting, "key")->text, named->text) == 0) {
            return true;
        }
    }
    return false;
}

/* A place fills two number settings: both must exist. */
static bool is_valid_place(const json_t *settings, const json_t *place)
{
    const json_t *latitude = json_get(place, "latitude");
    const json_t *longitude = json_get(place, "longitude");
    return strcmp(latitude->text, longitude->text) != 0 && has_number_setting(settings, latitude) &&
           has_number_setting(settings, longitude);
}

bool manifest_settings_are_valid(const json_t *settings)
{
    if (settings == NULL) {
        return true;
    }
    if (!json_is_array(settings) || json_count(settings) > APP_SETTINGS_MAX) {
        return false;
    }
    const json_t *setting;
    json_for_each(setting, settings)
    {
        int type = setting_type(setting);
        if (type < 0 || (type == APP_SETTING_PLACE && !is_valid_place(settings, setting)) ||
            !has_valid_default(setting, type)) {
            return false;
        }
        /* Two settings under one key would be one value with two forms. */
        const char *key = json_get(setting, "key")->text;
        for (const json_t *earlier = settings->child; earlier != setting; earlier = earlier->next) {
            if (strcmp(json_get(earlier, "key")->text, key) == 0) {
                return false;
            }
        }
    }
    return true;
}

static bool is_number_text(const char *text)
{
    const char *at = text + (*text == '-' ? 1 : 0);
    int         digits = 0, points = 0;
    for (; *at != '\0'; at++) {
        if (*at == '.') {
            points++;
        } else if (*at >= '0' && *at <= '9') {
            digits++;
        } else {
            return false;
        }
    }
    return digits > 0 && points <= 1;
}

static bool matches_type(const json_t *setting, int type, const char *value)
{
    /* Empty is "not set", whatever the type. */
    if (value[0] == '\0') {
        return true;
    }
    switch (type) {
    case APP_SETTING_NUMBER:
        return is_number_text(value);
    case APP_SETTING_TOGGLE:
        return strcmp(value, "0") == 0 || strcmp(value, "1") == 0;
    case APP_SETTING_URL:
        return manifest_is_server_value(value);
    case APP_SETTING_LINK:
        return manifest_is_link_value(value);
    case APP_SETTING_LIST:
        return is_list_value(value);
    case APP_SETTING_CHOICE: {
        const json_t *option;
        json_for_each(option, json_get(setting, "options"))
        {
            if (strcmp(option->text, value) == 0) {
                return true;
            }
        }
        return false;
    }
    default:
        return true;
    }
}

/* A value ends up in a URL or in a request header: a line break in it would be a header of the
 * user's own making. Version 1 is ASCII. */
static bool is_printable(const char *text)
{
    for (const char *character = text; *character != '\0'; character++) {
        if (*character < ' ' || *character > '~') {
            return false;
        }
    }
    return true;
}

/* Items separated by '\n': none empty, none too long, printable. */
static bool is_list_value(const char *value)
{
    size_t length = 0;
    for (const char *at = value;; at++) {
        if (*at == '\n' || *at == '\0') {
            if (length == 0 || length > APP_LIST_ITEM_MAX) {
                return false;
            }
            if (*at == '\0') {
                return true;
            }
            length = 0;
        } else if (*at < ' ' || *at > '~') {
            return false;
        } else {
            length++;
        }
    }
}

bool app_manifest_accepts_setting(const char *json, const char *key, const char *value, bool *is_secret)
{
    json_t       *root = json_parse(json);
    bool          accepted = false;
    const json_t *setting;
    json_for_each(setting, json_get(root, "settings"))
    {
        int type = setting_type(setting);
        if (type < 0 || strcmp(json_get(setting, "key")->text, key) != 0) {
            continue;
        }
        /* A list's items are each checked by matches_type(); between them, '\n' is the only line break
         * a value may have. */
        accepted = strlen(value) <= APP_SETTING_VALUE_MAX &&
                   (type == APP_SETTING_LIST || is_printable(value)) && matches_type(setting, type, value);
        if (is_secret != NULL) {
            *is_secret = type == APP_SETTING_SECRET;
        }
        break;
    }
    json_free(root);
    return accepted;
}

int app_manifest_unset_settings(const char *json, app_manifest_stored_fn stored, void *context)
{
    json_t *root = json_parse(json);
    /* A manifest that does not parse (memory ran out) decides nothing. */
    int           unset = 0;
    const json_t *setting;
    json_for_each(setting, json_get(root, "settings"))
    {
        if (setting_type(setting) < 0) {
            continue;
        }
        /* Saved empty, or never saved and without a default to stand for it. */
        int state = stored(context, json_get(setting, "key")->text);
        if (state == APP_SETTING_STORED_EMPTY ||
            (state == APP_SETTING_NOT_STORED && json_get(setting, "default") == NULL)) {
            unset |= APP_SETTINGS_SOME_UNSET;
            if (json_is_true(json_get(setting, "required"))) {
                unset |= APP_SETTINGS_REQUIRED_UNSET;
            }
        }
    }
    json_free(root);
    return unset;
}

bool app_manifest_is_server_setting(const char *json, const char *key)
{
    json_t *root = json_parse(json);
    /* A manifest that does not parse (memory ran out) protects every key. */
    bool          is_server = root == NULL;
    const json_t *setting;
    json_for_each(setting, json_get(root, "settings"))
    {
        const json_t *named = json_get(setting, "key");
        if (json_is_string(named) && strcmp(named->text, key) == 0) {
            is_server = setting_type(setting) == APP_SETTING_URL || setting_type(setting) == APP_SETTING_LINK;
            break;
        }
    }
    json_free(root);
    return is_server;
}

int app_manifest_setting_default(const char *json, const char *key, char *value, size_t value_size)
{
    json_t *root = json_parse(json);
    if (!json_is_object(root)) {
        json_free(root);
        return -3;
    }
    int           length = -1;
    const json_t *setting;
    json_for_each(setting, json_get(root, "settings"))
    {
        const json_t *named = json_get(setting, "key");
        const json_t *preset = json_get(setting, "default");
        if (!json_is_string(named) || strcmp(named->text, key) != 0 || preset == NULL ||
            setting_type(setting) < 0) {
            continue;
        }
        size_t used = 0;
        bool   fits = value_size > 0;
        if (json_is_string(preset)) {
            used = strlen(preset->text);
            fits = used < value_size;
            if (fits) {
                memcpy(value, preset->text, used + 1);
            }
        } else if (json_is_array(preset)) {
            const json_t *item;
            json_for_each(item, preset)
            {
                size_t item_length = json_is_string(item) ? strlen(item->text) : 0;
                size_t separator = used > 0 ? 1 : 0;
                if (!fits || used + separator + item_length >= value_size) {
                    fits = false;
                    break;
                }
                if (separator) {
                    value[used++] = '\n';
                }
                memcpy(value + used, item->text, item_length);
                used += item_length;
                value[used] = '\0';
            }
        }
        length = fits ? (int)used : -2;
        break;
    }
    json_free(root);
    return length;
}

int app_manifest_setting_type(const char *json, const char *key)
{
    json_t *root = json_parse(json);
    if (!json_is_object(root)) {
        json_free(root);
        return -2;
    }
    int           found = -1;
    const json_t *setting;
    json_for_each(setting, json_get(root, "settings"))
    {
        int type = setting_type(setting);
        if (type >= 0 && strcmp(json_get(setting, "key")->text, key) == 0) {
            found = type;
            break;
        }
    }
    json_free(root);
    return found;
}

int app_manifest_secret_keys(const char *json, char keys[][APP_SETTING_KEY_MAX + 1], int capacity)
{
    json_t *root = json_parse(json);
    if (!json_is_object(root)) {
        json_free(root);
        return -1;
    }
    int           count = 0;
    const json_t *setting;
    json_for_each(setting, json_get(root, "settings"))
    {
        if (setting_type(setting) == APP_SETTING_SECRET && count < capacity) {
            strcpy(keys[count++], json_get(setting, "key")->text);
        }
    }
    json_free(root);
    return count;
}
