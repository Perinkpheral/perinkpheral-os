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
#include <strings.h>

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

#define TCP_SCHEME "tcp://"

/* The host of a TCP address, "tcp://name:port" and nothing more: the port is always written, no
 * scheme implies one. False for any other text. */
static bool host_in_tcp_address(const char *address, host_t *host)
{
    if (!manifest_starts_with(address, TCP_SCHEME)) {
        return false;
    }
    const char *text = address + sizeof TCP_SCHEME - 1;
    size_t      length = strlen(text);
    if (length == 0 || strpbrk(text, "/?#@") != NULL) {
        return false;
    }
    for (const char *at = text; *at != '\0'; at++) {
        if (*at <= ' ' || *at > '~') {
            return false; /* no name has a space in it */
        }
    }
    *host = host_of(text, length);
    return host->port != BAD_PORT && host->port != NO_PORT && host->name_length > 0;
}

bool app_manifest_is_tcp_address(const char *address)
{
    host_t host;
    return host_in_tcp_address(address, &host);
}

bool app_manifest_has_tcp_scheme(const char *address)
{
    return strncasecmp(address, TCP_SCHEME, sizeof TCP_SCHEME - 1) == 0;
}

bool app_manifest_address_fits(const char *address, bool is_exchange)
{
    return is_exchange ? app_manifest_is_tcp_address(address) : !app_manifest_has_tcp_scheme(address);
}

bool app_manifest_tcp_address(const char *address, char *name, size_t name_size, int *port)
{
    host_t host;
    if (!host_in_tcp_address(address, &host) || host.name_length >= name_size) {
        return false;
    }
    memcpy(name, host.name, host.name_length);
    name[host.name_length] = '\0';
    *port = host.port;
    return true;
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

/* A server and nothing more: "https://ha.example.org", "http://192.168.1.10:32400", or a TCP
 * address with its port, "tcp://192.168.1.61:5000". No path, no query, no user name or password
 * before the host. */
bool manifest_is_server_value(const char *value)
{
    host_t host;
    if (host_in_tcp_address(value, &host)) {
        return true;
    }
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

/* Whether the manifest declares `key` as a url setting: the only kind that authorizes a TCP
 * destination. A value kept from before an update changed the setting's type authorizes none. */
static bool is_url_setting(const json_t *root, const char *key)
{
    const json_t *setting;
    json_for_each(setting, json_get(root, "settings"))
    {
        const json_t *name = json_get(setting, "key"), *type = json_get(setting, "type");
        if (name != NULL && json_is_string(name) && strcmp(name->text, key) == 0) {
            return type != NULL && json_is_string(type) && strcmp(type->text, "url") == 0;
        }
    }
    return false;
}

bool app_manifest_allows_url(const char *json, const char *url, app_manifest_value_fn value_of, void *context)
{
    errno = 0;
    host_t host;
    /* A TCP destination is authorized only with its port named: by a literal "name:port", or by
     * a setting that itself holds a TCP address. A setting authorizes its own scheme only. */
    bool is_tcp = host_in_tcp_address(url, &host);
    if (!is_tcp && !host_in_url(url, &host)) {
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
            bool is_named = has_value &&
                            (is_tcp ? is_url_setting(root, key) && host_in_tcp_address(server, &named)
                                    : host_in_url(server, &named));
            if (is_named && is_same_name(&named, &host) && named.port == host.port) {
                allowed = true;
                break;
            }
            continue;
        }
        /* A name listed without a port is the name at its scheme's own. */
        named = host_of(listed->text, strlen(listed->text));
        bool is_same_port = named.port == NO_PORT ? !is_tcp && is_scheme_port(host.port)
                                                  : named.port == host.port;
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
