/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "web_server.h"

#include "host.h"
#include "m3_area.h"
#include "ota.h"
#include "image_layout.h"
#include "poller.h"
#include "power.h"
#include "reset.h"
#include "menu_order.h"
#include "settings.h"
#include "storage.h"
#include "web_apps.h"
#include "web_device.h"
#include "web_ota.h"
#include "web_screen.h"
#include "web_settings_json.h"
#include "status.h"
#include "wifi.h"
#include "units.h"
#include "esp_log.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "captive_portal.h"
#include "web_connections.h"
#include "priorities.h"
#include "freertos/task.h"
#include "esp_http_server.h"
#include "esp_app_desc.h"
#include "memory.h"
#include "web_util.h"
#include "glyphs.h"
#include "devtools.h"

static const char *TAG = "web";

/* Maximum silence of a sender within a request. */
#define RECEIVE_TIMEOUT_S 10
#define HOST_HEADER_MAX   64
#define ORIGIN_HEADER_MAX (HOST_HEADER_MAX + 8) /* includes the "https://" prefix */

/* The page, gzip-packed at build time. */
extern const char index_html_start[] asm("_binary_index_html_gz_start");
extern const char index_html_end[] asm("_binary_index_html_gz_end");

static bool s_is_up;

bool web_server_is_confirmed_on_device(httpd_req_t *request, const char *first, const char *second, int icon,
                                       const char *action)
{
    switch (host_confirm_on_device(first, second, icon, action)) {
    case HOST_ANSWER_CONFIRMED:
        return true;
    case HOST_ANSWER_BUSY:
        web_send_failure(request, WEB_STATUS_BUSY, "Device busy.");
        return false;
    case HOST_ANSWER_NOT_CONFIRMED:
        break;
    }
    web_send_failure(request, WEB_STATUS_FORBIDDEN, "Not confirmed.");
    return false;
}

/* Requests from another site's page in a browser on the same network carry its Origin
 * and are refused unless they come from the device's own page; tools that are not
 * browsers send no Origin and pass.
 * True when the request's Host is one of the device's own: its address on the network or
 * its access point, or its host name. DNS rebinding makes another site's name resolve to
 * the device, so its Origin and Host agree with each other but not with these. */
static bool is_addressed_to_device(const char *host)
{
    size_t        name_length = strcspn(host, ":"); /* without the port */
    wifi_status_t wifi;
    wifi_get_status(&wifi);
    appconf_t settings;
    settings_read(&settings);
    char local_name[sizeof settings.hostname + sizeof ".local"];
    snprintf(local_name, sizeof local_name, "%s.local", settings.hostname);
    const char *const own[] = { wifi.address, WIFI_SETUP_ADDRESS, settings.hostname, local_name };
    for (size_t i = 0; i < sizeof own / sizeof own[0]; i++) {
        if (own[i][0] != '\0' && strlen(own[i]) == name_length &&
            strncasecmp(own[i], host, name_length) == 0) {
            return true;
        }
    }
    return false;
}

static bool refuses_cross_site(httpd_req_t *request)
{
    /* A header too long for its buffer leaves the buffer empty. */
    char origin[ORIGIN_HEADER_MAX] = "", host[HOST_HEADER_MAX] = "";
    bool has_host = httpd_req_get_hdr_value_str(request, "Host", host, sizeof host) == ESP_OK;
    bool has_origin = httpd_req_get_hdr_value_str(request, "Origin", origin, sizeof origin) !=
                      ESP_ERR_NOT_FOUND;
    /* A request without Origin is not a cross-site browser request (command line, the
     * device's own tools). An Origin too long to read is not ours. */
    const char *scheme_end = has_origin ? strstr(origin, "://") : NULL;
    bool is_own_page = !has_origin || (has_host && scheme_end != NULL && strcmp(scheme_end + 3, host) == 0);
    if (is_own_page && has_host && is_addressed_to_device(host)) {
        return false;
    }
    ESP_LOGW(TAG, "refused a request from another site");
    httpd_resp_set_status(request, "403 Forbidden");
    httpd_resp_sendstr(request, "Forbidden.");
    return true;
}

/* The page shows the message; the status says whose fault it was: the request, a busy
 * device or the storage. */

static bool should_open_portal(httpd_req_t *request)
{
    char host[HOST_HEADER_MAX] = "";
    httpd_req_get_hdr_value_str(request, "Host", host, sizeof host);
    wifi_status_t wifi;
    wifi_get_status(&wifi);
    appconf_t configuration;
    settings_read(&configuration);
    return request->method == HTTP_GET &&
           captive_portal_redirect(wifi_phase_has_access_point(wifi.phase), host, request->uri, wifi.address,
                                   configuration.hostname);
}

static esp_err_t open_portal(httpd_req_t *request)
{
    httpd_resp_set_status(request, "302 Found");
    httpd_resp_set_hdr(request, "Location", CAPTIVE_PORTAL_URL);
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, NULL, 0);
}

/* The page is part of the image, so the image hash is its ETag: a browser holding this
 * page gets a not-modified answer instead of 55 KB. Always revalidated: after an update
 * a cached page would talk to a new API. */
#define PAGE_TAG_HASH_BYTES 8
#define PAGE_TAG_LENGTH     (2 + 2 * PAGE_TAG_HASH_BYTES) /* two quotes plus the hash in hex */

static const char *page_tag(void)
{
    static char tag[PAGE_TAG_LENGTH + 1];
    if (tag[0] == '\0') {
        const uint8_t *hash = esp_app_get_description()->app_elf_sha256;
        char          *at = tag;
        *at++ = '"';
        for (int index = 0; index < PAGE_TAG_HASH_BYTES; index++, at += 2) {
            snprintf(at, 3, "%02x", hash[index]);
        }
        *at++ = '"';
        *at = '\0';
    }
    return tag;
}

static esp_err_t handle_page(httpd_req_t *request)
{
    if (should_open_portal(request)) {
        return open_portal(request);
    }
    const char *tag = page_tag();
    httpd_resp_set_hdr(request, "ETag", tag);
    httpd_resp_set_hdr(request, "Cache-Control", "no-cache");
    char has[PAGE_TAG_LENGTH + 1] = "";
    if (httpd_req_get_hdr_value_str(request, "If-None-Match", has, sizeof has) == ESP_OK &&
        strcmp(has, tag) == 0) {
        httpd_resp_set_status(request, "304 Not Modified");
        return httpd_resp_send(request, NULL, 0);
    }
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Content-Encoding", "gzip");
    return httpd_resp_send(request, index_html_start, index_html_end - index_html_start);
}

static httpd_handle_t s_server;

/* The heap is critically low: page connections are closed and the memory their
 * requests held is freed. */
static void close_connections(void)
{
    web_connections_shed(s_server);
}

bool web_server_has_memory(httpd_req_t *request, memory_need_t need)
{
    if (need == MEMORY_FOR_A_GLYPH_PACK &&
        (request->content_len < 1 || request->content_len > GLYPHS_PACK_MAX_BYTES)) {
        /* The handler rejects invalid sizes before allocating a pack. */
        return true;
    }
    bool has = need == MEMORY_FOR_A_GLYPH_PACK ? memory_has_glyph_pack(request->content_len)
                                               : memory_has(need);
    if (has) {
        return true;
    }
    web_send_failure(request, WEB_STATUS_BUSY, "Not enough memory.");
    return false;
}

/* A request that waits runs on its own task so the server task keeps answering. */
typedef struct {
    esp_err_t (*handler)(httpd_req_t *request);
    httpd_req_t *request; /* the server's copy, owned here until completed */
} waiting_t;

static atomic_bool s_is_waiting; /* one such request at a time */

static void answer_waiting(void *argument)
{
    waiting_t *waiting = argument;
    esp_err_t  result = waiting->handler(waiting->request);
    /* A truncated catalog is signalled to the page only by a closed connection. */
    web_connections_complete(waiting->request, result);
    free(waiting);
    atomic_store(&s_is_waiting, false);
    vTaskDelete(NULL);
}

static esp_err_t answer_off_the_server(httpd_req_t *request, const web_route_t *route)
{
    if (atomic_exchange(&s_is_waiting, true)) {
        return web_send_failure(request, WEB_STATUS_BUSY, "Device busy.");
    }
    waiting_t *waiting = malloc(sizeof *waiting);
    if (waiting == NULL || httpd_req_async_handler_begin(request, &waiting->request) != ESP_OK) {
        free(waiting);
        atomic_store(&s_is_waiting, false);
        return web_send_failure(request, WEB_STATUS_BUSY, "Not enough memory.");
    }
    waiting->handler = route->handler;
    if (xTaskCreate(answer_waiting, "web_waits", STACK_WEB_WAITS, waiting, PRIORITY_SERVER, NULL) != pdPASS) {
        /* The copy is answered through and then released. */
        web_send_failure(waiting->request, WEB_STATUS_BUSY, "Not enough memory.");
        httpd_req_async_handler_complete(waiting->request);
        free(waiting);
        atomic_store(&s_is_waiting, false);
    }
    return ESP_OK;
}

static esp_err_t answer_route(httpd_req_t *request)
{
    const web_route_t *route = request->user_ctx;
    if (route->scope != WEB_OPEN && refuses_cross_site(request)) {
        return ESP_OK;
    }
    /* The session of a waiting route begins on the poller, after the poll in progress
     * (run_fetch_job asks for the memory then). Checked here on arrival, the poll's own
     * session would refuse a request that only had to wait its turn. What the handler
     * takes before that (a body, the application list) is a page's worth, which a session
     * in progress leaves. */
    memory_need_t need = route->memory;
    if (route->pace == WEB_WAITS && need == MEMORY_FOR_A_SESSION) {
        need = MEMORY_FOR_A_PAGE;
    }
    if (need != WEB_NO_MEMORY_NEED && !web_server_has_memory(request, need)) {
        return ESP_OK;
    }
    if (route->pace == WEB_WAITS) {
        return answer_off_the_server(request, route);
    }
    return route->handler(request);
}

static void register_routes(httpd_handle_t server, const web_route_t *routes, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        const httpd_uri_t uri = { .uri = routes[i].uri,
                                  .method = routes[i].method,
                                  .handler = answer_route,
                                  .user_ctx = (void *)&routes[i] };
        ESP_ERROR_CHECK(httpd_register_uri_handler(server, &uri));
    }
}

/* Captive portal: a phone on the setup access point probes pages of its own to test
 * connectivity; every name resolves here (captive_dns), and redirecting to the device's
 * page makes the phone show it. A request addressed to the device's own address, and
 * every request while the access point is down, gets "not found". */
static esp_err_t handle_not_found(httpd_req_t *request, httpd_err_code_t error)
{
    (void)error;
    if (should_open_portal(request)) {
        return open_portal(request);
    }
    return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "not found");
}

static const web_route_t ROUTES[] = {
    { "/", HTTP_GET, handle_page, WEB_NO_MEMORY_NEED, WEB_OPEN, WEB_AT_ONCE },
};

/* Sockets of the device (CONFIG_LWIP_MAX_SOCKETS) and their holders: the server three
 * (listen, control receive, control send; see /api/dev/sockets), the access point's name
 * server one permanently, the poller one for its single request. The rest serve the
 * page's connections. */
#define WEB_SERVER_OWN_SOCKETS 3
#define NAME_SERVER_SOCKETS    1
#define POLLER_SOCKETS         1
#define WEB_PAGE_SOCKETS                                                                                     \
    (CONFIG_LWIP_MAX_SOCKETS - WEB_SERVER_OWN_SOCKETS - NAME_SERVER_SOCKETS - POLLER_SOCKETS)
_Static_assert(WEB_PAGE_SOCKETS >= 6, "a browser opens six to a host at once: give lwIP more sockets");

void web_server_start(void)
{
    httpd_config_t server_config = HTTPD_DEFAULT_CONFIG();
    server_config.recv_wait_timeout = RECEIVE_TIMEOUT_S;
    /* Installing an application hashes files and reads a manifest on this task. */
    server_config.stack_size = STACK_WEB_SERVER;
    server_config.task_priority = PRIORITY_SERVER;
    /* A phone on the setup access point opens several connections at once and keeps
     * them; with all sockets taken the next one would wait for nothing, so the oldest is
     * closed instead. */
    server_config.lru_purge_enable = true;
    /* The oldest is closed only when the server holds its maximum, and the device's sockets
     * are shared: a maximum above the free sockets makes accept fail ("error in accept
     * (23)") while nothing is purged, and the page stays dead until a browser releases a
     * connection. The maximum is therefore what the other holders leave. */
    server_config.max_open_sockets = WEB_PAGE_SOCKETS;
    server_config.max_uri_handlers = WEB_ROUTE_COUNT(ROUTES) + WEB_DEVICE_ROUTE_COUNT + WEB_OTA_ROUTE_COUNT +
                                     WEB_APPS_ROUTE_COUNT + WEB_SCREEN_ROUTE_COUNT;
#ifdef CONFIG_APP_DEV_CONSOLE
    server_config.max_uri_handlers += DEVTOOLS_ROUTE_COUNT;
#endif
    httpd_handle_t server = NULL;
    esp_err_t      err = httpd_start(&server, &server_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "cannot start: %s", esp_err_to_name(err));
        return;
    }
    s_server = server;
    memory_on_pressure(close_connections);
    register_routes(server, ROUTES, WEB_ROUTE_COUNT(ROUTES));
    register_routes(server, WEB_DEVICE_ROUTES, WEB_DEVICE_ROUTE_COUNT);
    register_routes(server, WEB_OTA_ROUTES, WEB_OTA_ROUTE_COUNT);
    register_routes(server, WEB_APPS_ROUTES, WEB_APPS_ROUTE_COUNT);
    register_routes(server, WEB_SCREEN_ROUTES, WEB_SCREEN_ROUTE_COUNT);
#ifdef CONFIG_APP_DEV_CONSOLE
    register_routes(server, DEVTOOLS_ROUTES, DEVTOOLS_ROUTE_COUNT);
    ESP_LOGW(TAG, "development tools are on at /api/dev");
#endif
    ESP_ERROR_CHECK(httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, handle_not_found));
    s_is_up = true;
    ESP_LOGI(TAG, "serving on port %d", server_config.server_port);
}

bool web_server_is_up(void)
{
    return s_is_up;
}
