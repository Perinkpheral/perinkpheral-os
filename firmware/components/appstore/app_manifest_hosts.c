/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
/* Where an application may send a request: the hosts its manifest and its address settings name,
 * and which redirects keep its headers. */
#include "app_manifest.h"
#include "app_manifest_parts.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "json_tree.h"
#include "host_api.h"
#include "units.h"
static char lower(char character)
{
    return character >= 'A' && character <= 'Z' ? (char)(character + ('a' - 'A')) : character;
}

/* A host as a URL or a manifest names it: the name, and the port when written. */
typedef struct {
    const char *name;
    size_t      name_length;
    int         port; /* NO_PORT: none written */
} host_t;

#define NO_PORT    0
#define BAD_PORT   (-1) /* not a number from 1 to 65535: matches nothing */
#define PORT_MOST  65535
#define HTTP_PORT  80
#define HTTPS_PORT 443

/* "name" or "name:port", `length` characters of it. */
static host_t host_of(const char *text, size_t length)
{
    host_t      host = { text, length, NO_PORT };
    const char *colon = memchr(text, ':', length);
    if (colon != NULL) {
        host.name_length = (size_t)(colon - text);
        /* Digits only, never past 65535: a port is counted, not overflowed. */
        int         port = 0;
        const char *digit = colon + 1;
        for (; digit < text + length && *digit >= '0' && *digit <= '9' && port <= PORT_MOST; digit++) {
            port = port * 10 + (*digit - '0');
        }
        host.port = digit == text + length && digit > colon + 1 && port >= 1 && port <= PORT_MOST ? port
                                                                                                  : BAD_PORT;
    }
    return host;
}

/* The host of an http or https URL, its port the scheme's own when the URL names none; false when
 * the URL has no host to be sure of. */
static bool host_in_url(const char *url, host_t *host)
{
    bool        is_https = manifest_starts_with(url, "https://");
    const char *text = is_https                               ? url + sizeof "https://" - 1
                       : manifest_starts_with(url, "http://") ? url + sizeof "http://" - 1
                                                              : NULL;
    if (text == NULL) {
        return false;
    }
    /* An '@' is refused: in "user@host" the part before the @ would be taken for the host. */
    size_t length = strcspn(text, "/?#");
    if (length == 0 || memchr(text, '@', length) != NULL) {
        return false;
    }
    *host = host_of(text, length);
    if (host->port == BAD_PORT) {
        return false;
    }
    if (host->port == NO_PORT) {
        host->port = is_https ? HTTPS_PORT : HTTP_PORT;
    }
    return host->name_length > 0;
}

/* Host names are case-insensitive. */
static bool is_same_name(const host_t *host, const host_t *other)
{
    if (host->name_length != other->name_length) {
        return false;
    }
    for (size_t i = 0; i < host->name_length; i++) {
        if (lower(host->name[i]) != lower(other->name[i])) {
            return false;
        }
    }
    return true;
}

static bool is_scheme_port(int port)
{
    return port == HTTP_PORT || port == HTTPS_PORT;
}

bool app_manifest_is_same_host(const char *url, const char *other_url)
{
    host_t host, other;
    if (!host_in_url(url, &host) || !host_in_url(other_url, &other)) {
        return false;
    }
    /* http://name and https://name are one host: a server that sends visitors to the safe door is
     * not sending them elsewhere. */
    return is_same_name(&host, &other) &&
           (host.port == other.port || (is_scheme_port(host.port) && is_scheme_port(other.port)));
}

bool app_manifest_is_same_origin(const char *url, const char *other_url)
{
    host_t host, other;
    return host_in_url(url, &host) && host_in_url(other_url, &other) &&
           manifest_starts_with(url, "https://") == manifest_starts_with(other_url, "https://") &&
           host.port == other.port && is_same_name(&host, &other);
}

bool app_manifest_redirect_keeps_headers(const char *first_url, const char *next_url, bool from_https)
{
    return app_manifest_is_same_host(first_url, next_url) &&
           (!from_https || manifest_starts_with(next_url, "https://"));
}

/* A server and nothing more: "https://ha.example.org", "http://192.168.1.10:32400". No path, no
 * query, no user name or password before the host. */
bool manifest_is_server_value(const char *value)
{
    host_t host;
    return host_in_url(value, &host) && strpbrk(strstr(value, "://") + 3, "/?#") == NULL;
}

/* A whole address: http or https, a host to be sure of, and only printable characters (no space, no
 * line break). */
bool manifest_is_link_value(const char *value)
{
    host_t host;
    if (!host_in_url(value, &host)) {
        return false;
    }
    for (const char *at = value; *at != '\0'; at++) {
        if (*at <= ' ' || *at > '~') {
            return false;
        }
    }
    return true;
}

bool app_manifest_allows_url(const char *json, const char *url, app_manifest_value_fn value_of, void *context)
{
    errno = 0;
    host_t host;
    if (!host_in_url(url, &host)) {
        return false;
    }
    json_t *root = json_parse(json);
    if (root == NULL) {
        return false;
    }
    bool          allowed = false;
    bool          allocation_failed = false;
    const json_t *listed;
    json_for_each(listed, json_get(root, "hosts"))
    {
        if (!json_is_string(listed)) {
            continue;
        }
        host_t named;
        char   server[APP_SETTING_VALUE_MAX + 1];
        if (manifest_starts_with(listed->text, "{{")) {
            /* Wherever the user said the server is: the host of that setting, at the port it has
             * there. */
            char   key[APP_SETTING_KEY_MAX + 1];
            size_t key_length = strlen(listed->text) - 4; /* without the braces */
            if (value_of == NULL || key_length > APP_SETTING_KEY_MAX) {
                continue;
            }
            memcpy(key, listed->text + 2, key_length);
            key[key_length] = '\0';
            errno = 0;
            bool has_value = value_of(context, key, server, sizeof server);
            allocation_failed |= !has_value && errno == ENOMEM;
            if (has_value && host_in_url(server, &named) && is_same_name(&named, &host) &&
                named.port == host.port) {
                allowed = true;
                break;
            }
            continue;
        }
        /* A name listed without a port is the name at its scheme's own. */
        named = host_of(listed->text, strlen(listed->text));
        bool is_same_port = named.port == NO_PORT ? is_scheme_port(host.port) : named.port == host.port;
        if (is_same_name(&named, &host) && is_same_port) {
            allowed = true;
            break;
        }
    }
    json_free(root);
    /* Parsing a later setting's default may clear an earlier allocation failure. */
    errno = !allowed && allocation_failed ? ENOMEM : 0;
    return allowed;
}
