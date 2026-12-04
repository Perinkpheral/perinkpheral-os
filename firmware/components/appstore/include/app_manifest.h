/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "json_pick.h"
#include "manifest_limits.h"

#ifdef __cplusplus
extern "C" {
#endif

/* manifest.json of an application, as far as the host reads it:
 *
 *   { "name": "plex", "title": "Now Playing", "version": "0.1.0",
 *     "abi": 3, "fullscreen": false,
 *     "polls": [
 *       { "url": "http://192.168.1.10:32400/status/sessions",
 *         "headers": { "X-Plex-Token": "{{token}}" }, "every": 15 } ] }
 *
 * Fields the host does not know are skipped, so a manifest written for a later host still loads.
 * Pure, host-tested. */

/* The name is the application's folder, its key in the catalog and, after a prefix that
 * separates applications from the host, the NVS namespace of its store, which limits its length. */
#define APP_NAME_MAX                   MANIFEST_NAME_MAX
#define APP_TITLE_MAX                  MANIFEST_TITLE_MAX
#define APP_NOTIFICATION_TIMEOUT_MAX_S 3600 /* an hour */
#define APP_VERSION_MAX                MANIFEST_VERSION_MAX
#define APP_AUTHOR_MAX                 MANIFEST_AUTHOR_MAX

/* What the host fetches for the application and how often. A poll is known to the application by
 * its number in the manifest. */
#define APP_POLLS_MAX          MANIFEST_POLLS_MAX
#define APP_POLL_EVERY_MIN_S   MANIFEST_POLL_EVERY_MIN_S
#define APP_POLL_EVERY_MAX_S   MANIFEST_POLL_EVERY_MAX_S
#define APP_POLL_BODY_MAX      MANIFEST_POLL_BODY_MAX
#define APP_URL_MAX            MANIFEST_URL_MAX
#define APP_POLL_EVERY_UNSET_S (15 * 60) /* pace left to a setting that has no default */
#define APP_HEADERS_MAX        MANIFEST_HEADERS_MAX
#define APP_HEADER_NAME_MAX    MANIFEST_HEADER_NAME_MAX
#define APP_HEADER_VALUE_MAX   MANIFEST_HEADER_VALUE_MAX

/* An application may bring an icon, drawn like the host's own: 11 rows of 11 characters,
 * '#' for ink and '.' for paper.
 *
 *     "icon": [ "...........", "....###....", ... ]
 *
 * The device draws it beside the title in its list, a cell two pixels; the web page draws it
 * larger. */
#define APP_ICON_CELLS MANIFEST_ICON_CELLS

typedef struct {
    char name[APP_NAME_MAX + 1]; /* a-z, 0-9, '-' and '_' */
    /* What the menu shows: APP_TITLE_MAX characters, UTF-8. */
    char title[APP_TITLE_MAX * MANIFEST_TEXT_BYTES_PER_CHARACTER + 1];
    char version[APP_VERSION_MAX + 1]; /* empty when the manifest has none */
    char author[APP_AUTHOR_MAX + 1];   /* empty for legacy packages */
    /* A setting has "required": true. Perinkpheral OS shows "Not set up" while one has no value. */
    bool has_required_settings;
    /* The least firmware it runs on, as app_version_number() reads "0.1.8": the SDK it was built
     * with says so. 0: any. */
    uint32_t firmware;
    uint32_t abi;        /* preserved from the manifest through loading */
    bool     fullscreen; /* absent means false: under the header */
    bool     system;     /* asks for the system API; absent means false */
    /* Writes files of its own ("writes_files"): HOST_FILES_WRITER_MAX of them are kept for it.
     * Absent means false: it only reads its package. */
    bool writes_files;
    /* How many certificate authorities it trusts beside the browsers' set, for its own requests
     * ("certificates": files of its package). */
    uint8_t certificate_count;
    uint8_t poll_formats[APP_POLLS_MAX];
    /* The intents subscribed to under "intents": bit HOST_INTENT_* of each. */
    uint32_t intents;
    /* Not from the manifest: the host's identifier of this application, derived from its code and
     * its manifest, never 0. Set by the code that lists the installed applications. */
    uint32_t id;
    uint8_t  poll_count;
    uint8_t  response_format;
    uint8_t  poll_picks; /* one bit per poll selecting picked delivery */

    uint8_t  manual_polls; /* one bit per poll; no automatic triggers */
    uint32_t poll_every_s[APP_POLLS_MAX];
    /* The setting a poll's pace is the user's choice in ("every": "{{key}}"), or empty;
     * poll_every_s holds while nothing is chosen. */
    char poll_every_key[APP_POLLS_MAX][MANIFEST_SETTING_KEY_MAX + 1];
    /* The icon, when the manifest has one: a row per word, the leftmost cell the highest of its
     * APP_ICON_CELLS bits, a set bit ink. */
    bool has_icon;
    /* One bit per poll without a "url": a refresh poll, the application's own requests. */
    uint8_t refresh_polls;
    /* Seconds a notification of this application stays on the screen before Perinkpheral OS
     * dismisses it ("notification_timeout", 1..APP_NOTIFICATION_TIMEOUT_MAX_S). 0: absent, it
     * stays until a press. */
    uint16_t notification_timeout_s;
    uint16_t icon[APP_ICON_CELLS];
} app_manifest_t;

static inline bool app_manifest_poll_is_manual(const app_manifest_t *manifest, int poll)
{
    return (manifest->manual_polls & (1u << poll)) != 0;
}

typedef struct {
    char name[APP_HEADER_NAME_MAX + 1];
    char value[APP_HEADER_VALUE_MAX + 1];
} app_header_t;

/* One poll in full. The URL, header values and body are as written, with {{key}} still to be
 * replaced (see text_template.h). */
typedef struct {
    char         url[APP_URL_MAX + 1];
    int          method;                      /* HOST_HTTP_*, GET when absent */
    char         body[APP_POLL_BODY_MAX + 1]; /* template, expanded at send time */
    app_header_t headers[APP_HEADERS_MAX];
    int          header_count;
    uint32_t     every_s;
    char         every_key[MANIFEST_SETTING_KEY_MAX + 1]; /* see poll_every_key */
    /* The paths to pick out of a JSON answer (see json_pick.h). None: the application takes the
     * answer as it comes, in pieces. */
    char    pick[JSON_PICK_PATHS_MAX][JSON_PICK_PATH_MAX + 1];
    uint8_t pick_count;
    uint8_t response_format;
    bool    manual; /* starts only with poll_run; no periodic interval */
    /* "each": the list setting the poll goes over, one request per item, {{key}} being that item;
     * empty for a poll of one request. */
    char each_key[MANIFEST_SETTING_KEY_MAX + 1];
    /* "prefix": the poll takes only the items that begin with it, and {{key}} is the item without
     * it; empty: it takes the items no other poll of the same list claims by a prefix of its own,
     * which are then in each_others. One list, several sources: "MOEX:SBER" and "AAPL". */
    char each_prefix[MANIFEST_EACH_PREFIX_MAX + 1];
    char each_others[APP_POLLS_MAX][MANIFEST_EACH_PREFIX_MAX + 1];
    int  each_other_count;
} app_poll_t;

typedef enum {
    APP_MANIFEST_OK,
    APP_MANIFEST_NOT_JSON,
    APP_MANIFEST_BAD_NAME,    /* missing, too long, or characters outside the set */
    APP_MANIFEST_BAD_TITLE,   /* missing, empty or too long */
    APP_MANIFEST_BAD_FIELD,   /* a known field of the wrong type or too long */
    APP_MANIFEST_OTHER_ABI,   /* missing, or not the ABI this host speaks */
    APP_MANIFEST_BAD_HOSTS,   /* "hosts" is not a list of a few host names */
    APP_MANIFEST_BAD_SETTING, /* "settings" is not a list of valid settings */
    APP_MANIFEST_BAD_INTENT,  /* "intents" is not a list of kinds the host knows */
    APP_MANIFEST_BAD_POLL,    /* too many polls, an invalid request or automatic interval */
} app_manifest_result_t;

app_manifest_result_t app_manifest_parse(const char *json, app_manifest_t *manifest);

/* "0.1.8", or a build's "0.1.8-0adbfb4", as a number that orders versions: 1008 for 0.1.8. False
 * when it is no such version; each part 0 to 999. */
bool app_version_number(const char *text, uint32_t *number);

/* Whether an application runs on the firmware of `firmware_version`, as a build says it. A firmware
 * that cannot say runs all. */
bool app_manifest_runs_on(const app_manifest_t *manifest, const char *firmware_version);

/* The poll numbered `poll` of a manifest that app_manifest_parse() accepted. Read on demand: a poll
 * in full is too large to keep for every installed application. */
app_manifest_result_t app_manifest_parse_poll(const char *json, int poll, app_poll_t *parsed);

/* For the log and for the tool that checks a manifest before it ships. */
const char *app_manifest_result_text(app_manifest_result_t result);

/* What the user sets for an application, declared in its manifest:
 *
 *     "settings": [
 *       { "key": "token", "type": "secret", "title": "Plex token" },
 *       { "key": "units", "type": "choice", "title": "Units",
 *         "options": ["celsius", "fahrenheit"], "help": "..." }
 *     ]
 *
 * The device's web page draws a form from it without running the application. A value is
 * text in the application's own store under `key`, so the code reads it with kv_get() by the
 * same name and the host puts it into URLs and headers as {{key}}.
 *
 * A setting may have a "default": what the page shows while nothing is set. Nothing is
 * stored for it; the application has to mean the same when kv_get() finds nothing.
 *
 * A place is asked for by its name, and a request needs where it is:
 *
 *       { "key": "city", "type": "place", "title": "City",
 *         "latitude": "lat", "longitude": "lon" },
 *       { "key": "lat", "type": "number", "title": "Latitude" },
 *       { "key": "lon", "type": "number", "title": "Longitude" }
 *
 * The page offers places as the name is typed and, with the one chosen, fills the two number
 * settings the place names; it does not show them. */
#define APP_SETTINGS_MAX        MANIFEST_SETTINGS_MAX
#define APP_SETTING_KEY_MAX     MANIFEST_SETTING_KEY_MAX
#define APP_SETTING_TITLE_MAX   MANIFEST_SETTING_TITLE_MAX
#define APP_SETTING_HELP_MAX    MANIFEST_SETTING_HELP_MAX
#define APP_SETTING_VALUE_MAX   MANIFEST_SETTING_VALUE_MAX
#define APP_SETTING_OPTIONS_MAX MANIFEST_SETTING_OPTIONS_MAX
#define APP_SETTING_OPTION_MAX  MANIFEST_SETTING_OPTION_MAX

typedef enum {
    APP_SETTING_TEXT,
    APP_SETTING_SECRET, /* the page can write it and cannot read it back */
    APP_SETTING_NUMBER,
    APP_SETTING_CHOICE, /* one of "options" */
    APP_SETTING_TOGGLE, /* "1" or "0" */
    APP_SETTING_PLACE,  /* the name of a place; see below */
    APP_SETTING_URL,    /* a server of the user's own: "https://ha.example.org", no path */
    APP_SETTING_LINK,   /* a whole address the user was given: a calendar's "https://host/path?key" */
    APP_SETTING_LIST,   /* items separated by '\n', as many as the value holds */
} app_setting_type_t;
#define APP_LIST_ITEM_MAX MANIFEST_LIST_ITEM_MAX

/* Whether `value` may be stored under `key`: the manifest has such a setting, and the value fits
 * its type. `is_secret` may be NULL. The manifest is one that app_manifest_parse() accepted. */
/* Whether `key` is a setting of the "url" type: where the user said the server is. The
 * application's requests go there, so it is the user's to write and never the application's. */
bool app_manifest_is_server_setting(const char *json, const char *key);

/* A pace as a person writes it ("15 min", "1 h", "3 hours", "30 s", or seconds as a number) in
 * seconds; 0 when the text is not one. */
uint32_t app_manifest_interval_seconds(const char *text);

bool app_manifest_accepts_setting(const char *json, const char *key, const char *value, bool *is_secret);

typedef bool (*app_manifest_value_fn)(void *context, const char *key, char *value, size_t value_size);
/* What the store holds under a setting's key. */
#define APP_SETTING_STORED       1    /* a value */
#define APP_SETTING_STORED_EMPTY 0    /* saved empty */
#define APP_SETTING_NOT_STORED   (-1) /* never saved: its default applies, if it has one */
#define APP_SETTING_UNKNOWN      (-2) /* cannot be read: taken for a value */
typedef int (*app_manifest_stored_fn)(void *context, const char *key);
/* Which settings have no value - saved empty, or never saved and without a "default":
 * APP_SETTINGS_SOME_UNSET when any has none, with APP_SETTINGS_REQUIRED_UNSET when one of them
 * has "required": true. */
#define APP_SETTINGS_SOME_UNSET     1
#define APP_SETTINGS_REQUIRED_UNSET 2
int app_manifest_unset_settings(const char *json, app_manifest_stored_fn stored, void *context);

/* Where an application may send requests of its own (http_send): the manifest's "hosts", up
 * to APP_HOSTS_MAX names, each as it stands in a URL ("api.example.com", "192.168.1.10:32400")
 * or "{{key}}" for the server the user named in the setting of the "url" type under that key,
 * whose value `value_of` gives. True when the URL is http or https and its host is one of them.
 * A TCP address is allowed by a literal entry that names its port, or by a setting whose value
 * is a TCP address with the same host and port; an http or https setting allows no TCP address,
 * and a TCP setting no URL.
 * On allocation failure, returns false with errno ENOMEM. The manifest's own polls are the
 * author's and are not held to the list.
 *
 * A server of the user's own is how an application reaches what lives in a home: a poll or
 * a request may begin with "{{key}}" of such a setting ("{{server}}/api/states"), and only begin
 * with it. */
/* A TCP exchange (raw_tcp_send) travels the request path as a request of this method, its address
 * in place of the URL and its bytes in place of the body. Never a HOST_HTTP_* value. */
#define APP_REQUEST_TCP 1000
/* "tcp://name:port" and nothing more, the port 1..65535. */
bool app_manifest_is_tcp_address(const char *address);
/* Anything that starts with the scheme, whole address or not, in any case of letters: what an
 * HTTP request must never be given, as a URL or as a redirect. */
bool app_manifest_has_tcp_scheme(const char *address);
/* An exchange takes a whole TCP address; a poll or an http_send() nothing with the TCP scheme. */
bool app_manifest_address_fits(const char *address, bool is_exchange);
/* The name, terminated, and the port of such an address. False when it is none or the name does
 * not fit. */
bool app_manifest_tcp_address(const char *address, char *name, size_t name_size, int *port);

#define APP_HOSTS_MAX MANIFEST_HOSTS_MAX
#define APP_HOST_MAX  MANIFEST_HOST_MAX
/* False with errno ENOMEM if authorization could not finish due to allocation failure,
 * including a setting lookup; later entries cannot clear that failure. A matching
 * entry still authorizes the destination. */
bool app_manifest_allows_url(const char *json, const char *url, app_manifest_value_fn value_of,
                             void *context);

/* The "default" of the setting under `key`, as it would be stored (a list's items with a line break
 * between them), terminated in `value`. Returns its length; -1 when the setting has none or the
 * manifest no such setting, -2 when it does not fit, -3 when the manifest cannot be parsed. */
int app_manifest_setting_default(const char *json, const char *key, char *value, size_t value_size);

/* The type of the setting under `key`, an app_setting_type_t; -1 when the manifest has none, -2
 * when the manifest cannot be parsed. */
int app_manifest_setting_type(const char *json, const char *key);

/* The keys of the settings of the "secret" type; returns how many, or -1 when the manifest cannot
 * be parsed. */
int app_manifest_secret_keys(const char *json, char keys[][16], int capacity);

/* The files of the certificate authorities the application trusts beside the browsers' set,
 * for its own requests ("certificates"); returns how many, at most `capacity`, or -1 when the
 * manifest cannot be parsed. */
int app_manifest_certificates(const char *json, char files[][MANIFEST_FILE_NAME_MAX + 1], int capacity);

/* Whether a poll over a list ("each") takes this item, by its "prefix" or by the prefixes of
 * the other polls of the list; `value` is then what stands for {{key}}: the item without the
 * prefix. */
bool app_manifest_poll_matches(const app_poll_t *poll, const char *item, const char **value);

/* Whether two http or https URLs name the same host and port (an unwritten port is the scheme's
 * own, and http and https of one name are one host): what a redirect is measured against. */
bool app_manifest_is_same_host(const char *url, const char *other_url);
/* Same scheme, case-insensitive host name and effective port; invalid URLs never match. */
bool app_manifest_is_same_origin(const char *url, const char *other_url);

/* App headers stay on the original host, and a hop from HTTPS may
 * carry them only to HTTPS. Call with the current hop's scheme. */
bool app_manifest_redirect_keeps_headers(const char *first_url, const char *next_url, bool from_https);

/* 1-13 of a-z, 0-9, - and _: what an application may be called. */
bool app_manifest_is_valid_name(const char *name);

/* Id-based services must never resolve one application's work to another. */
bool app_manifest_id_conflicts(const app_manifest_t *apps, int count, const char *name, uint32_t id);

#ifdef __cplusplus
}
#endif
