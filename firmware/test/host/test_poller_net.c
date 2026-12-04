/* SPDX-License-Identifier: MIT */
/* The real HTTP fetcher with in-memory reads and no network sockets. */
#include "tinytest.h"
#include <stdlib.h>
#include <ctype.h>
#include <strings.h>
#include "freertos/task.h"
static void *request_calloc(size_t count, size_t size);
static void *request_malloc(size_t size);
#define calloc request_calloc
#define malloc request_malloc
#define time   poller_test_time
#include "../../main/poller_session.c"
#include "../../main/poller_deliver.c"
#include "../../main/poller_net.c"
#undef time
#undef calloc
#undef malloc

static int         json_allocations, fail_json_at;
static bool        json_only_authorization, in_host_loop;
static bool        use_setting_defaults;
static const char *fail_default_key;
static int         default_lookups;
/* ESP-IDF allocators need not set errno when they return NULL. */
static bool refuse_json_allocation(void)
{
    return (!json_only_authorization || in_host_loop) && ++json_allocations == fail_json_at;
}
static void *json_test_calloc(size_t count, size_t size)
{
    return refuse_json_allocation() ? NULL : calloc(count, size);
}
static void *json_test_malloc(size_t size)
{
    return refuse_json_allocation() ? NULL : malloc(size);
}
#define calloc json_test_calloc
#define malloc json_test_malloc
#include "../../components/appstore/json_tree.c"
#undef calloc
#undef malloc

static bool      fail_request_allocation, fail_list_allocation, fail_client_init, fail_manifest;
static esp_err_t header_error;
static void     *request_calloc(size_t count, size_t size)
{
    return fail_request_allocation ? NULL : calloc(count, size);
}
static void *request_malloc(size_t size)
{
    return fail_list_allocation && size == HOST_LIST_BYTES ? NULL : malloc(size);
}

static time_t wall_time = 1795780800;
static int    clock_reads;
time_t        poller_test_time(time_t *result)
{
    clock_reads++;
    if (result != NULL) {
        *result = wall_time;
    }
    return wall_time;
}

static int                      response_status, read_failure, read_calls, cleanups, consumer_calls;
static size_t                   body_bytes, received;
static int64_t                  clock_ms;
static bool                     consumer_accepts, fail_open, expire_read;
static bool                     parsed_ca, parsed_extra;
static int                      certificate_parse_calls;
static bool                     mutex_taken, online = true, complete_body = true;
static int                      socket_error, tls_error_code, certificate_flags, header_failure;
static esp_err_t                open_error, tls_failure;
static bool                     failed_before_first_with_type;
static int                      delivered_status;
static bool                     delivered_only_on_screen;
static const char              *manifest_json;
static esp_http_client_config_t active_client;
static char                    *retry_header;
static int                      cooldown_seconds, cooldown_calls;
static int64_t                  content_length_override = -2;
static const char              *content_type = "application/json";
static const char               MOCK_BODY[] = "{\"value\":42}";
static bool                     mock_success, mock_picked;
static int                      delivered_replies;
static bool                     refuse_rest;
static int                      delivered_pieces, last_flags, header_deliveries;
static bool                     delivered_closing, refuse_headers;
static int                      tcp_script_result, tcp_script_pieces, tcp_delivered_format;

static int          clients_alive;
static bool         persistent_connection;
static int          opens, client_inits, closes, test_socket = -1;
static bool         stale_open, stale_headers, partial_headers, change_during_delivery;
static bool         completed_header, expire_open, fail_fresh, lost_answer;
static int          shutdowns;
static int64_t      stale_wait_ms, fresh_deadline_ms;
static int          fresh_timeout_ms;
static char         client_url[APP_URL_MAX + 1];
static app_header_t client_headers[APP_HEADERS_MAX + 4];
static int          client_header_count;
static const char  *next_location;

/* State observed by the manual open/fetch/read API in ESP-IDF v5.5.5.
 * Response fixtures describe wire input; getters expose the parsed response. */
static enum { CLIENT_INIT, CLIENT_CONNECTED, CLIENT_HEADERS_SENT, CLIENT_RESPONSE } client_state;
static char    client_host[APP_URL_MAX + 1], client_scheme[16], client_path[APP_URL_MAX + 1];
static char    client_query[APP_URL_MAX + 1], client_username[APP_URL_MAX + 1];
static char    client_password[APP_URL_MAX + 1];
static int     client_port, client_status, connected_events, disconnected_events, data_events, error_events;
static int64_t client_length, client_processed;
static bool    client_chunked, client_chunk_complete, chunked_response, transport_selected;
static int     redirect_counter;
static bool    process_again;
static size_t  cached_bytes, prefetch_bytes, body_offset;
static const char *client_location, *post_data;
static int         post_length;

static void client_event(esp_http_client_handle_t client, int id, void *data, int length)
{
    if (id == HTTP_EVENT_ON_CONNECTED) {
        connected_events++;
    } else if (id == HTTP_EVENT_DISCONNECTED) {
        disconnected_events++;
    } else if (id == HTTP_EVENT_ON_DATA) {
        data_events++;
    } else if (id == HTTP_EVENT_ERROR) {
        error_events++;
    }
    if (active_client.event_handler != NULL) {
        esp_http_client_event_t event = { .event_id = id,
                                          .client = client,
                                          .user_data = active_client.user_data,
                                          .data = data,
                                          .data_len = length };
        CHECK(active_client.event_handler(&event) == ESP_OK);
    }
}

static int header_index(const char *name)
{
    for (int i = 0; i < client_header_count; i++) {
        if (strcasecmp(client_headers[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static void trimmed_copy(char *to, size_t capacity, const char *from)
{
    while (isspace((unsigned char)*from)) {
        from++;
    }
    size_t length = strlen(from);
    while (length > 0 && isspace((unsigned char)from[length - 1])) {
        length--;
    }
    CHECK(length < capacity);
    snprintf(to, capacity, "%.*s", (int)length, from);
}

esp_err_t esp_http_client_set_header(esp_http_client_handle_t client, const char *name, const char *value)
{
    if (client == NULL || name == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (value == NULL) {
        return esp_http_client_delete_header(client, name);
    }
    if (header_error != ESP_OK) {
        return header_error;
    }
    int index = header_index(name);
    if (index < 0) {
        CHECK(client_header_count < (int)(sizeof client_headers / sizeof *client_headers));
        index = client_header_count++;
        trimmed_copy(client_headers[index].name, sizeof client_headers[index].name, name);
    }
    trimmed_copy(client_headers[index].value, sizeof client_headers[index].value, value);
    return ESP_OK;
}

esp_err_t esp_http_client_delete_header(esp_http_client_handle_t client, const char *name)
{
    if (client == NULL || name == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    int index = header_index(name);
    if (index < 0) {
        return ESP_ERR_NOT_FOUND;
    }
    memmove(&client_headers[index], &client_headers[index + 1],
            (size_t)(client_header_count - index - 1) * sizeof *client_headers);
    client_header_count--;
    return ESP_OK;
}

esp_err_t esp_http_client_get_header(esp_http_client_handle_t client, const char *name, char **value)
{
    if (client == NULL || name == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    int index = header_index(name);
    *value = index < 0 ? NULL : client_headers[index].value;
    return ESP_OK;
}

esp_err_t esp_http_client_delete_all_headers(esp_http_client_handle_t client)
{
    if (client == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    client_header_count = 0;
    return ESP_OK;
}

/* URL fields omitted by set_url retain their previous values, except path/query.
 * The fixture uses HTTP(S) URLs and relative Location paths, as the real parser does. */
esp_err_t esp_http_client_set_url(esp_http_client_handle_t client, const char *url)
{
    if (client == NULL || url == NULL || *url == '\0' || strpbrk(url, " \r\n\t") != NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    char        host[sizeof client_host] = "", scheme[sizeof client_scheme] = "";
    int         port = client_port;
    const char *path = url, *authority = strstr(url, "://");
    if (authority != NULL) {
        snprintf(scheme, sizeof scheme, "%.*s", (int)(authority - url), url);
        authority += 3;
        path = authority + strcspn(authority, "/?#");
        const char *host_start = authority, *at = memchr(authority, '@', (size_t)(path - authority));
        if (at != NULL) {
            const char *colon = memchr(authority, ':', (size_t)(at - authority));
            snprintf(client_username, sizeof client_username, "%.*s",
                     (int)((colon != NULL ? colon : at) - authority), authority);
            if (colon != NULL) {
                snprintf(client_password, sizeof client_password, "%.*s", (int)(at - colon - 1), colon + 1);
            }
            host_start = at + 1;
        }
        const char *host_end;
        if (*host_start == '[') {
            host_start++;
            host_end = memchr(host_start, ']', (size_t)(path - host_start));
            if (host_end == NULL) {
                return ESP_ERR_INVALID_ARG;
            }
        } else {
            host_end = host_start + strcspn(host_start, ":/?#");
        }
        if (host_end == host_start) {
            return ESP_ERR_INVALID_ARG;
        }
        snprintf(host, sizeof host, "%.*s", (int)(host_end - host_start), host_start);
        const char *port_start = *host_end == ']' ? host_end + 1 : host_end;
        if (strcasecmp(scheme, "http") == 0) {
            port = 80;
        } else if (strcasecmp(scheme, "https") == 0) {
            port = 443;
        }
        if (port_start < path && *port_start == ':') {
            char *end;
            long  parsed = strtol(port_start + 1, &end, 10);
            if (end != path || end == port_start + 1 || parsed < 0 || parsed > UINT16_MAX) {
                return ESP_ERR_INVALID_ARG;
            }
            port = (int)parsed;
        }
    } else if (*url != '/' && *url != '?' && *url != '#') {
        return ESP_ERR_INVALID_ARG;
    }
    if (*host != '\0') {
        bool changed = *client_host != '\0' && strcasecmp(client_host, host) != 0;
        strlcpy(client_host, host, sizeof client_host);
        if (changed) {
            if (esp_http_client_set_header(client, "Host", host) != ESP_OK) {
                return ESP_ERR_NO_MEM;
            }
            esp_http_client_clear_response_buffer(client);
            esp_http_client_close(client);
        }
    }
    if (*scheme != '\0') {
        strlcpy(client_scheme, scheme, sizeof client_scheme);
    }
    if (port != client_port) {
        client_port = port;
        esp_http_client_clear_response_buffer(client);
        esp_http_client_close(client);
    }
    size_t path_length = strcspn(path, "?#");
    snprintf(client_path, sizeof client_path, "%.*s", (int)path_length, path);
    if (path_length == 0) {
        strlcpy(client_path, "/", sizeof client_path);
    }
    const char *query = strchr(path, '?'), *fragment = strchr(path, '#');
    client_query[0] = '\0';
    if (query != NULL && (fragment == NULL || query < fragment)) {
        snprintf(client_query, sizeof client_query, "%.*s", (int)strcspn(query + 1, "#"), query + 1);
    }
    strlcpy(client_url, url, sizeof client_url);
    return ESP_OK;
}

esp_err_t esp_http_client_set_method(esp_http_client_handle_t client, esp_http_client_method_t method)
{
    (void)client;
    active_client.method = method;
    return ESP_OK;
}
esp_err_t esp_http_client_set_user_data(esp_http_client_handle_t client, void *data)
{
    if (client == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    active_client.user_data = data;
    return ESP_OK;
}
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t client, const char *data, int length)
{
    post_data = data;
    post_length = data == NULL ? 0 : length;
    if (data == NULL) {
        return esp_http_client_set_header(client, "Content-Type", NULL);
    }
    char     *value = NULL;
    esp_err_t err = esp_http_client_get_header(client, "Content-Type", &value);
    return err != ESP_OK || value != NULL
               ? err
               : esp_http_client_set_header(client, "Content-Type", "application/x-www-form-urlencoded");
}
bool esp_http_client_is_persistent_connection(esp_http_client_handle_t client)
{
    /* The fixture models Connection: close/keep-alive on a framed response. */
    return client != NULL && persistent_connection &&
           (chunked_response || client_length >= 0 || active_client.method == HTTP_METHOD_HEAD ||
            client_status / 100 == 1 || client_status == 204 || client_status == 304);
}

SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    return &mutex_taken;
}
int xSemaphoreTake(SemaphoreHandle_t lock, unsigned wait)
{
    (void)wait;
    CHECK(!*lock);
    *lock = true;
    return pdTRUE;
}
void xSemaphoreGive(SemaphoreHandle_t lock)
{
    CHECK(*lock);
    *lock = false;
}
int64_t esp_timer_get_time(void)
{
    return clock_ms * US_PER_MS;
}
esp_err_t esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *timer)
{
    (void)args;
    *timer = &clock_ms;
    return ESP_OK;
}
esp_err_t esp_timer_stop(esp_timer_handle_t timer)
{
    (void)timer;
    return ESP_OK;
}
esp_err_t esp_timer_start_once(esp_timer_handle_t timer, uint64_t delay)
{
    (void)timer;
    (void)delay;
    return ESP_OK;
}
int test_shutdown(int socket, int how)
{
    CHECK(socket == test_socket && how == SHUT_RDWR);
    shutdowns++;
    return 0;
}
const char *esp_err_to_name(esp_err_t error)
{
    (void)error;
    return "test error";
}
esp_err_t esp_crt_bundle_attach(void *config)
{
    (void)config;
    return ESP_OK;
}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config)
{
    if (fail_client_init) {
        return NULL;
    }
    CHECK(clients_alive == 0);
    clients_alive++;
    client_inits++;
    client_state = CLIENT_INIT;
    client_host[0] = client_username[0] = client_password[0] = '\0';
    strlcpy(client_scheme, "http", sizeof client_scheme);
    client_port = 80;
    client_header_count = 0;
    cached_bytes = body_offset = 0;
    client_length = client_processed = client_status = 0;
    client_chunked = client_chunk_complete = transport_selected = process_again = false;
    redirect_counter = 0;
    post_data = client_location = NULL;
    post_length = 0;
    active_client = *config;
    if (active_client.timeout_ms == 0) {
        active_client.timeout_ms = 5000;
    }
    esp_http_client_handle_t client = &active_client;
    if (esp_http_client_set_url(client, config->url) != ESP_OK) {
        esp_http_client_cleanup(client);
        return NULL;
    }
    char host[APP_URL_MAX + 8];
    bool ipv6 = strchr(client_host, ':') != NULL;
    snprintf(host, sizeof host, ipv6 ? "[%s]" : "%s", client_host);
    if (client_port != 80 && client_port != 443) {
        size_t length = strlen(host);
        snprintf(host + length, sizeof host - length, ":%d", client_port);
    }
    if (esp_http_client_set_header(client, "User-Agent",
                                   config->user_agent != NULL ? config->user_agent
                                                              : "ESP32 HTTP Client/1.0") != ESP_OK ||
        esp_http_client_set_header(client, "Host", host) != ESP_OK) {
        esp_http_client_cleanup(client);
        return NULL;
    }
    return client;
}
esp_err_t esp_http_client_open(esp_http_client_handle_t client, int length)
{
    opens++;
    post_length = length;
    client_processed = 0;
    body_offset = 0;
    client_location = NULL;
    process_again = false;
    /* prepare resets the parser, without clearing cached response data or headers. */
    client_chunk_complete = false;
    if (expire_open && opens == 2) {
        clock_ms = s_cut.by_ms;
        abort_if_late(NULL);
        client_event(client, HTTP_EVENT_ERROR, NULL, 0);
        return ESP_FAIL;
    }
    if (opens == 3) {
        fresh_deadline_ms = s_cut.by_ms;
        fresh_timeout_ms = active_client.timeout_ms;
    }
    transport_selected = true;
    if (fail_open || (fail_fresh && opens == 3)) {
        client_event(client, HTTP_EVENT_ERROR, NULL, 0);
        return open_error;
    }
    if (client_state < CLIENT_CONNECTED) {
        client_state = CLIENT_CONNECTED;
        client_event(client, HTTP_EVENT_ON_CONNECTED, NULL, 0);
    }
    CHECK(s_cut.socket == esp_http_client_get_socket(client));
    if (next_location != NULL && opens > 1) {
        response_status = 200;
    }
    if (length >= 0) {
        esp_http_client_delete_header(client, "Transfer-Encoding");
        bool length_required = active_client.method != HTTP_METHOD_GET &&
                               active_client.method != HTTP_METHOD_HEAD &&
                               active_client.method != HTTP_METHOD_DELETE;
        if (length != 0 || length_required) {
            char value[16];
            snprintf(value, sizeof value, "%d", length);
            esp_http_client_set_header(client, "Content-Length", value);
        } else {
            esp_http_client_delete_header(client, "Content-Length");
        }
    } else {
        esp_http_client_set_header(client, "Transfer-Encoding", "chunked");
        esp_http_client_delete_header(client, "Content-Length");
    }
    if (stale_open && opens == 2) {
        /* request_send closes internally before open dispatches ERROR. */
        esp_http_client_close(client);
        client_event(client, HTTP_EVENT_ERROR, NULL, 0);
        return ESP_ERR_HTTP_WRITE_DATA;
    }
    client_state = CLIENT_HEADERS_SENT;
    client_event(client, HTTP_EVENT_HEADERS_SENT, NULL, 0);
    return ESP_OK;
}
int esp_http_client_get_socket(esp_http_client_handle_t client)
{
    return client == NULL || client_state < CLIENT_CONNECTED ? -1 : test_socket;
}
static void reply_header(char *name, char *value)
{
    esp_http_client_event_t event = { .event_id = HTTP_EVENT_ON_HEADER,
                                      .client = &active_client,
                                      .user_data = active_client.user_data,
                                      .header_key = name,
                                      .header_value = value };
    if (active_client.event_handler != NULL) {
        CHECK(active_client.event_handler(&event) == ESP_OK);
    }
}
static void parse_body(esp_http_client_handle_t client, char *bytes, size_t count)
{
    if (mock_success) {
        memcpy(bytes, MOCK_BODY + body_offset, count);
    } else {
        memset(bytes, 'x', count);
    }
    body_offset += count;
    body_bytes -= count;
    client_processed += (int64_t)count;
    if (body_bytes == 0 && complete_body) {
        client_chunk_complete = true;
    }
    client_event(client, HTTP_EVENT_ON_DATA, bytes, (int)count);
}
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t client)
{
    if (client_state < CLIENT_HEADERS_SENT) {
        return ESP_FAIL;
    }
    client_status = -1;
    if (stale_headers && opens == 2) {
        clock_ms += stale_wait_ms;
        if (completed_header) {
            reply_header("Content-Type", "application/json");
        }
        /* A status line or partial header produces no ON_HEADER/ON_DATA event. */
        if (partial_headers) {
            CHECK(!s_response_reported);
        }
        return ESP_FAIL;
    }
    if (header_failure != 0) {
        return header_failure;
    }
    reply_header("Content-Type", (char *)content_type);
    if (retry_header != NULL) {
        reply_header("Retry-After", retry_header);
    }
    if (mock_success) {
        reply_header("ETag", "\"revision-1\"");
        reply_header("Set-Cookie", "sid=probe");
    }
    client_location = next_location;
    client_status = response_status;
    client_length = chunked_response                ? -1
                    : content_length_override == -2 ? (int64_t)body_bytes
                                                    : content_length_override;
    client_processed = 0;
    client_chunked = chunked_response || client_length <= 0;
    client_chunk_complete = client_length == 0 || (body_bytes == 0 && complete_body);
    client_state = CLIENT_RESPONSE;
    size_t count = prefetch_bytes < body_bytes ? prefetch_bytes : body_bytes;
    if (count > 0) {
        char *bytes = malloc(count);
        CHECK(bytes != NULL);
        parse_body(client, bytes, count);
        free(bytes);
        cached_bytes += count;
    }
    return client_length > 0 ? client_length : 0;
}
int esp_http_client_get_status_code(esp_http_client_handle_t client)
{
    (void)client;
    return client_status;
}
int esp_http_client_read(esp_http_client_handle_t client, char *bytes, int capacity)
{
    read_calls++;
    int count = cached_bytes < (size_t)capacity ? (int)cached_bytes : capacity;
    if (count > 0) {
        if (mock_success) {
            memcpy(bytes, MOCK_BODY + body_offset - cached_bytes, (size_t)count);
        } else {
            memset(bytes, 'x', (size_t)count);
        }
        cached_bytes -= (size_t)count;
    }
    while (count < capacity && (client_chunked ? !client_chunk_complete : client_processed < client_length)) {
        if (body_bytes > 0) {
            size_t size = body_bytes < (size_t)(capacity - count) ? body_bytes : (size_t)(capacity - count);
            parse_body(client, bytes + count, size);
            count += (int)size;
            continue;
        }
        if (expire_read) {
            clock_ms += FIRMWARE_WITHIN_MS;
        }
        if (read_failure == 0 || read_failure == -ESP_ERR_HTTP_EAGAIN) {
            return count > 0 ? count : -ESP_ERR_HTTP_EAGAIN;
        }
        if (read_failure < 0 && count == 0 && !esp_http_client_is_complete_data_received(client)) {
            client_event(client, HTTP_EVENT_ERROR, NULL, 0);
            return ESP_FAIL;
        }
        return count;
    }
    return count;
}
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t client)
{
    if (client == NULL) {
        return ESP_FAIL;
    }
    CHECK(clients_alive == 1);
    clients_alive--;
    cleanups++;
    CHECK(s_cut.socket == -1);
    esp_http_client_close(client);
    client_header_count = 0;
    cached_bytes = 0;
    client_location = post_data = NULL;
    return ESP_OK;
}
esp_http_client_transport_t esp_http_client_get_transport_type(esp_http_client_handle_t client)
{
    (void)client;
    return strcasecmp(client_scheme, "https") == 0  ? HTTP_TRANSPORT_OVER_SSL
           : strcasecmp(client_scheme, "http") == 0 ? HTTP_TRANSPORT_OVER_TCP
                                                    : HTTP_TRANSPORT_UNKNOWN;
}
esp_err_t esp_http_client_set_redirection(esp_http_client_handle_t client)
{
    if (client == NULL || client_location == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (strcasecmp(client_scheme, "https") == 0 && strncasecmp(client_location, "https://", 8) != 0) {
        return ESP_ERR_HTTP_REDIRECT_DOWNGRADE;
    }
    esp_err_t err = esp_http_client_set_url(client, client_location);
    if (err == ESP_OK) {
        redirect_counter++;
        process_again = true;
    }
    return err;
}
esp_err_t esp_http_client_clear_response_buffer(esp_http_client_handle_t client)
{
    if (client == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    cached_bytes = 0;
    return ESP_OK;
}
esp_err_t esp_http_client_close(esp_http_client_handle_t client)
{
    if (client_state > CLIENT_INIT) {
        client_event(client, HTTP_EVENT_DISCONNECTED, NULL, 0);
        CHECK(s_cut.socket == -1);
        client_state = CLIENT_INIT;
        closes++;
    }
    return ESP_OK;
}
esp_err_t esp_http_client_get_url(esp_http_client_handle_t client, char *url, int capacity)
{
    if (client == NULL || url == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (*client_host == '\0' || *client_scheme == '\0' || *client_path == '\0') {
        return ESP_FAIL;
    }
    /* ESP-IDF includes the effective port, omits credentials/query and succeeds on truncation. */
    snprintf(url, (size_t)capacity, "%s://%s:%d%s", client_scheme, client_host, client_port, client_path);
    return ESP_OK;
}
int esp_http_client_write(esp_http_client_handle_t client, const char *bytes, int length)
{
    (void)client;
    (void)bytes;
    return client_state < CLIENT_HEADERS_SENT ? ESP_FAIL : length;
}
esp_err_t esp_http_client_set_timeout_ms(esp_http_client_handle_t client, int timeout)
{
    if (client == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    active_client.timeout_ms = timeout;
    return ESP_OK;
}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t client)
{
    (void)client;
    return client_chunked ? client_chunk_complete : client_processed == client_length;
}
bool esp_http_client_is_chunked_response(esp_http_client_handle_t client)
{
    (void)client;
    return client_chunked;
}
int64_t esp_http_client_get_content_length(esp_http_client_handle_t client)
{
    (void)client;
    return client_length;
}
int esp_http_client_get_and_clear_last_tls_error(esp_http_client_handle_t client, int *error, int *flags)
{
    if (client == NULL) {
        return ESP_FAIL;
    }
    if (!transport_selected) {
        return ESP_ERR_INVALID_STATE;
    }
    if (error != NULL) {
        *error = tls_error_code;
    }
    if (flags != NULL) {
        *flags = certificate_flags;
    }
    esp_err_t result = tls_failure;
    tls_error_code = certificate_flags = 0;
    tls_failure = ESP_OK;
    return result;
}
int esp_http_client_get_errno(esp_http_client_handle_t client)
{
    if (client == NULL || !transport_selected) {
        return -1;
    }
    int result = socket_error;
    socket_error = 0;
    return result;
}
void mbedtls_x509_crt_init(mbedtls_x509_crt *chain)
{
    memset(chain, 0, sizeof *chain);
}
void mbedtls_x509_crt_free(mbedtls_x509_crt *chain)
{
    (void)chain;
}
int mbedtls_x509_crt_parse_der(mbedtls_x509_crt *chain, const unsigned char *bytes, size_t length)
{
    certificate_parse_calls++;
    chain->ca_istrue = parsed_ca;
    chain->next = parsed_extra ? chain : NULL;
    (void)bytes;
    (void)length;
    return 0;
}
void mbedtls_ssl_conf_ca_chain(mbedtls_ssl_config *config, mbedtls_x509_crt *chain, void *revocations)
{
    (void)config;
    (void)chain;
    (void)revocations;
}
int app_kv_setting_state(void *context, const char *key)
{
    (void)context;
    (void)key;
    return APP_SETTING_NOT_STORED;
}
int32_t app_kv_get_or_default(const char *name, const char *key, void *value, int32_t capacity)
{
    (void)name;
    if (!use_setting_defaults) {
        return HOST_ERR_NOT_FOUND;
    }
    default_lookups++;
    bool fail_default = fail_default_key != NULL && strcmp(key, fail_default_key) == 0;
    if (fail_default) {
        fail_json_at = json_allocations + 1;
    }
    int length = app_manifest_setting_default(manifest_json, key, value, (size_t)capacity);
    if (fail_default) {
        fail_json_at = 0;
    }
    return length;
}
char *app_store_read_manifest(const char *root, const char *name)
{
    (void)root;
    (void)name;
    if (fail_manifest) {
        errno = ENOMEM;
        return NULL;
    }
    return manifest_json == NULL ? NULL : strdup(manifest_json);
}
long app_store_file_size(const char *root, const char *name, const char *file)
{
    (void)root;
    (void)name;
    (void)file;
    return -1;
}
long app_store_read_file(const char *root, const char *name, const char *file, long offset, void *bytes,
                         size_t capacity)
{
    (void)root;
    (void)name;
    (void)file;
    (void)offset;
    (void)bytes;
    (void)capacity;
    return -1;
}
void events_call_blocking(events_call_fn run, void *argument)
{
    in_host_loop = true;
    run(argument);
    in_host_loop = false;
}
bool wifi_is_online(void)
{
    return online;
}

static bool take(void *context, const uint8_t *piece, size_t length)
{
    CHECK(context == &received);
    CHECK(piece[0] == 'x');
    consumer_calls++;
    received += length;
    return consumer_accepts;
}

static void reset(void)
{
    poller_session_close_connection();
    CHECK(clients_alive == 0);
    persistent_connection = false;
    opens = client_inits = closes = client_header_count = 0;
    test_socket = -1;
    connected_events = disconnected_events = data_events = error_events = 0;
    prefetch_bytes = 0;
    chunked_response = false;
    stale_open = stale_headers = partial_headers = change_during_delivery = false;
    completed_header = expire_open = fail_fresh = lost_answer = false;
    stale_wait_ms = shutdowns = 0;
    next_location = NULL;
    fail_request_allocation = fail_list_allocation = fail_client_init = fail_manifest = false;
    json_allocations = fail_json_at = 0;
    json_only_authorization = in_host_loop = false;
    use_setting_defaults = false;
    fail_default_key = NULL;
    default_lookups = 0;
    header_error = ESP_OK;
    content_length_override = -2;
    content_type = "application/json";
    online = complete_body = true;
    socket_error = tls_error_code = certificate_flags = header_failure = 0;
    open_error = ESP_FAIL;
    tls_failure = ESP_OK;
    delivered_status = delivered_replies = 0;
    refuse_rest = false;
    delivered_pieces = last_flags = header_deliveries = 0;
    delivered_closing = refuse_headers = false;
    tcp_script_result = tcp_script_pieces = 0;
    tcp_delivered_format = -1;
    mock_success = false;
    manifest_json = NULL;
    retry_header = NULL;
    cooldown_seconds = cooldown_calls = 0;
    response_status = 200;
    body_bytes = HOST_DATA_CHUNK_MAX + 17;
    received = 0;
    read_failure = read_calls = cleanups = consumer_calls = 0;
    clock_ms = 0;
    consumer_accepts = true;
    fail_open = expire_read = false;
}

/* These assertions protect the SDK behavior on which the poller's tests depend. */
static void test_http_client_contract(void)
{
    reset();
    test_socket = 42;
    poller_session_abort_at(REQUEST_WITH_REDIRECTS_MS);
    esp_http_client_config_t config = { .url = "http://example.test:8080/file?q=one",
                                        .event_handler = on_http_event };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    CHECK(client != NULL && client_header_count == 2);
    char *value = NULL;
    CHECK(esp_http_client_get_header(client, "hOsT", &value) == ESP_OK);
    CHECK_STR(value, "example.test:8080");
    CHECK(esp_http_client_get_header(client, "User-Agent", &value) == ESP_OK);
    CHECK_STR(value, "ESP32 HTTP Client/1.0");
    CHECK(esp_http_client_get_header(client, "missing", &value) == ESP_OK && value == NULL);
    CHECK(esp_http_client_set_header(client, " HOST ", "  override.test \t") == ESP_OK);
    CHECK(client_header_count == 3); /* Lookup precedes trimming a new header's name. */
    CHECK(esp_http_client_set_header(client, "host", " replacement.test ") == ESP_OK);
    CHECK(client_header_count == 3);
    CHECK(esp_http_client_get_header(client, "Host", &value) == ESP_OK);
    CHECK_STR(value, "replacement.test");
    CHECK(esp_http_client_set_post_field(client, NULL, 0) == ESP_ERR_NOT_FOUND);
    CHECK(esp_http_client_set_post_field(client, "body", 4) == ESP_OK);
    CHECK(post_length == 4 && post_data != NULL);
    CHECK(esp_http_client_get_header(client, "Content-Type", &value) == ESP_OK);
    CHECK_STR(value, "application/x-www-form-urlencoded");
    CHECK(esp_http_client_set_post_field(client, NULL, 0) == ESP_OK);
    CHECK(post_length == 0 && post_data == NULL);
    CHECK(esp_http_client_delete_header(client, "Content-Type") == ESP_ERR_NOT_FOUND);
    CHECK(esp_http_client_delete_all_headers(client) == ESP_OK && client_header_count == 0);
    CHECK(esp_http_client_get_header(client, "Host", &value) == ESP_OK && value == NULL);
    CHECK(esp_http_client_get_socket(client) == -1 && connected_events == 0);
    CHECK(esp_http_client_set_redirection(client) == ESP_ERR_INVALID_ARG);
    CHECK(esp_http_client_write(client, "x", 1) == ESP_FAIL);
    CHECK(esp_http_client_fetch_headers(client) == ESP_FAIL);
    CHECK(esp_http_client_get_status_code(client) == 0);
    CHECK(esp_http_client_set_user_data(client, &config) == ESP_OK);
    CHECK(active_client.user_data == &config);
    CHECK(esp_http_client_set_user_data(client, NULL) == ESP_OK);
    CHECK(esp_http_client_set_timeout_ms(client, 123) == ESP_OK && active_client.timeout_ms == 123);

    CHECK(esp_http_client_set_header(client, "Transfer-Encoding", "chunked") == ESP_OK);
    CHECK(esp_http_client_set_header(client, "Content-Length", "99") == ESP_OK);
    CHECK(esp_http_client_open(client, 0) == ESP_OK);
    CHECK(connected_events == 1 && esp_http_client_get_socket(client) == 42);
    CHECK(esp_http_client_get_header(client, "Content-Length", &value) == ESP_OK && value == NULL);
    CHECK(esp_http_client_get_header(client, "Transfer-Encoding", &value) == ESP_OK && value == NULL);
    body_bytes = 3;
    prefetch_bytes = 2;
    CHECK(esp_http_client_fetch_headers(client) == 3);
    CHECK(esp_http_client_get_status_code(client) == 200);
    CHECK(esp_http_client_get_content_length(client) == 3);
    CHECK(!esp_http_client_is_chunked_response(client));
    CHECK(cached_bytes == 2 && data_events == 1 && !esp_http_client_is_complete_data_received(client));
    char bytes[8];
    CHECK(esp_http_client_read(client, bytes, 1) == 1 && cached_bytes == 1 && data_events == 1);
    CHECK(esp_http_client_clear_response_buffer(client) == ESP_OK && cached_bytes == 0);
    CHECK(esp_http_client_get_content_length(client) == 3 && client_processed == 2);
    CHECK(esp_http_client_read(client, bytes, sizeof bytes) == 1);
    CHECK(esp_http_client_is_complete_data_received(client) && data_events == 2);
    read_failure = -1;
    expire_read = true;
    CHECK(esp_http_client_read(client, bytes, sizeof bytes) == 0 && clock_ms == 0);
    CHECK(esp_http_client_get_content_length(client) == 3 && error_events == 0);
    expire_read = false;
    CHECK(esp_http_client_set_url(client, "http://EXAMPLE.test:8080/next?new=1") == ESP_OK);
    CHECK(connected_events == 1 && disconnected_events == 0);
    CHECK(esp_http_client_open(client, 0) == ESP_OK && connected_events == 1);
    char url[APP_URL_MAX + 1];
    CHECK(esp_http_client_get_url(client, url, sizeof url) == ESP_OK);
    CHECK_STR(url, "http://EXAMPLE.test:8080/next");
    CHECK(esp_http_client_get_url(client, url, 5) == ESP_OK);
    CHECK_STR(url, "http");

    /* Changing host closes and updates Host. Changing only port closes without updating Host. */
    CHECK(esp_http_client_set_url(client, "http://other.test:8080/path") == ESP_OK);
    CHECK(disconnected_events == 1 && esp_http_client_get_socket(client) == -1);
    CHECK(esp_http_client_get_header(client, "Host", &value) == ESP_OK);
    CHECK_STR(value, "other.test");
    CHECK(esp_http_client_open(client, 0) == ESP_OK && connected_events == 2);
    CHECK(esp_http_client_set_url(client, "https://other.test:8080/path") == ESP_OK);
    CHECK(disconnected_events == 1 && esp_http_client_get_socket(client) == 42);
    CHECK(esp_http_client_get_transport_type(client) == HTTP_TRANSPORT_OVER_SSL);
    client_location = "http://other.test/path";
    CHECK(esp_http_client_set_redirection(client) == ESP_ERR_HTTP_REDIRECT_DOWNGRADE);
    CHECK(client_port == 8080 && disconnected_events == 1);
    client_location = "https://other.test:8443/redirect?q=2";
    CHECK(esp_http_client_set_redirection(client) == ESP_OK && process_again && redirect_counter == 1);
    CHECK(disconnected_events == 2);
    CHECK(esp_http_client_get_header(client, "Host", &value) == ESP_OK);
    CHECK_STR(value, "other.test");
    CHECK(esp_http_client_open(client, 0) == ESP_OK && connected_events == 3);
    CHECK(client_location == NULL && !process_again);
    socket_error = ECONNRESET;
    CHECK(esp_http_client_get_errno(client) == ECONNRESET && esp_http_client_get_errno(client) == 0);
    tls_error_code = -0x1234;
    certificate_flags = 7;
    tls_failure = ESP_FAIL;
    int code, flags;
    CHECK(esp_http_client_get_and_clear_last_tls_error(client, &code, &flags) == ESP_FAIL);
    CHECK(code == -0x1234 && flags == 7);
    CHECK(esp_http_client_get_and_clear_last_tls_error(client, &code, &flags) == ESP_OK);
    CHECK(code == 0 && flags == 0);

    body_bytes = 0;
    prefetch_bytes = 0;
    content_length_override = 2;
    header_failure = -ESP_ERR_HTTP_EAGAIN;
    CHECK(esp_http_client_fetch_headers(client) == -ESP_ERR_HTTP_EAGAIN);
    CHECK(esp_http_client_get_status_code(client) == -1);
    header_failure = 0;
    CHECK(esp_http_client_fetch_headers(client) == 2);
    read_failure = 0;
    CHECK(esp_http_client_read(client, bytes, sizeof bytes) == -ESP_ERR_HTTP_EAGAIN);
    CHECK(!esp_http_client_is_complete_data_received(client));
    read_failure = -1;
    CHECK(esp_http_client_read(client, bytes, sizeof bytes) == ESP_FAIL && error_events == 1);
    CHECK(esp_http_client_open(client, 0) == ESP_OK);
    content_length_override = 0;
    CHECK(esp_http_client_fetch_headers(client) == 0 && esp_http_client_is_chunked_response(client));
    CHECK(esp_http_client_is_complete_data_received(client));
    CHECK(esp_http_client_read(client, bytes, sizeof bytes) == 0);
    CHECK(esp_http_client_open(client, 0) == ESP_OK);
    chunked_response = true;
    body_bytes = 1;
    CHECK(esp_http_client_fetch_headers(client) == 0 && esp_http_client_get_content_length(client) == -1);
    CHECK(!esp_http_client_is_complete_data_received(client));
    CHECK(esp_http_client_read(client, bytes, sizeof bytes) == 1);
    CHECK(esp_http_client_is_complete_data_received(client));
    poller_session_unwatch();
    CHECK(esp_http_client_close(client) == ESP_OK && disconnected_events == 3);
    CHECK(esp_http_client_close(client) == ESP_OK && disconnected_events == 3);
    CHECK(esp_http_client_cleanup(client) == ESP_OK && disconnected_events == 3);
    reset();
}

static bool fetch(size_t maximum, int *status)
{
    bool result = poller_net_fetch("https://example.test/file", maximum, take, &received, status);
    CHECK(cleanups == 1 && !mutex_taken);
    return result;
}

static app_delivery_kind_t delivered_kind;
static int32_t             delivered_length;
static bool                check_delivery(const char *name, const app_delivery_t *answer);
static bool                deliver(const char *name, const app_delivery_t *answer)
{
    if (answer->headers_only) {
        CHECK(read_calls == 0 && answer->flags == HOST_DATA_FIRST && !answer->is_closing);
        CHECK(answer->length == 0 && answer->data == NULL && answer->response != NULL);
        CHECK(answer_format(0, answer->headers, answer->response) == HOST_FORMAT_JSON);
        header_deliveries++;
        return !refuse_headers;
    }
    if (change_during_delivery) {
        poller_session_invalidate();
    }
    delivered_pieces++;
    delivered_closing = answer->is_closing;
    CHECK(!answer->is_closing || answer->flags == HOST_DATA_FAILED);
    last_flags = answer->flags;
    check_delivery(name, answer);
    return !refuse_rest;
}

static bool check_delivery(const char *name, const app_delivery_t *answer)
{
    delivered_kind = answer->kind;
    delivered_length = answer->response != NULL ? answer->response->length : -1;
    delivered_status = answer->http_status;
    failed_before_first_with_type = (answer->flags & HOST_DATA_FAILED) &&
                                    answer_format(0, answer->headers, answer->response) == HOST_FORMAT_JSON;
    delivered_only_on_screen = answer->only_on_screen;
    /* With the manifest's format set to JSON: only a raw-only answer stays raw. */
    tcp_delivered_format = answer_format(HOST_FORMAT_JSON, answer->headers, answer->response);
    if (!mock_success) {
        return true;
    }

    delivered_replies++;
    CHECK_STR(name, "probe");
    CHECK(answer->request == 0 && answer->http_status == 200);
    CHECK(answer->response != NULL);
    if (answer->response != NULL) {
        CHECK_STR(answer->response->etag, "\"revision-1\"");
        CHECK(answer->response->length == sizeof MOCK_BODY - 1);
    }
    char cookie[16] = { 0 };
    CHECK(answer_headers_get(answer->headers, "Set-Cookie", 10, 0, cookie, sizeof cookie) == 9);
    CHECK_STR(cookie, "sid=probe");
    if (mock_picked) {
        CHECK(answer->kind == APP_DELIVERY_VALUES && answer->picked != NULL);
        if (answer->picked != NULL) {
            const char *picked = json_pick_value(answer->picked, 0);
            CHECK(picked != NULL && strcmp(picked, "42") == 0);
        }
    } else {
        CHECK(answer->kind == APP_DELIVERY_PIECE);
        CHECK(answer->flags == (HOST_DATA_FIRST | HOST_DATA_LAST));
        CHECK(answer->length == sizeof MOCK_BODY - 1 && answer->data != NULL &&
              memcmp(answer->data, MOCK_BODY, sizeof MOCK_BODY - 1) == 0);
    }
    return true;
}

static void record_retry_after(int seconds)
{
    CHECK(read_calls == 0);
    cooldown_seconds = seconds;
    cooldown_calls++;
}

static bool poll_failure(bool picked)
{
    manifest_json =
        picked ? "{\"polls\":[{\"url\":\"https://example.test/file\",\"every\":3600,\"pick\":[\"value\"]}]}"
               : "{\"polls\":[{\"url\":\"https://example.test/file\",\"every\":3600}]}";
    bool network_failed = false;
    int  method = -1;
    CHECK(poller_net_poll("probe", 0, 0, &method, &network_failed) == 0);
    CHECK(method == HOST_HTTP_GET);
    return network_failed;
}

static void test_poll_memory_failures(void)
{
    reset();
    fail_request_allocation = true;
    bool network_failed = false;
    int  method = -1;
    CHECK(poller_net_poll("probe", 0, 0, &method, &network_failed) == 0);
    CHECK(delivered_status == HOST_FAILED_NO_MEMORY && delivered_only_on_screen);
    CHECK(delivered_kind == APP_DELIVERY_POLL_FAILED && !network_failed && method == -1);
    delivered_status = 0;
    poller_net_poll_not_made("probe", 0, HOST_FAILED_NO_MEMORY);
    CHECK(delivered_status == HOST_FAILED_NO_MEMORY && delivered_only_on_screen);
    poller_ask_t ask = { .number = INT32_MAX, .url = "https://example.test/file" };
    delivered_status = 0;
    poller_net_request("probe", &ask);
    CHECK(delivered_status == HOST_FAILED_NO_MEMORY && !delivered_only_on_screen);
    reset();
    fail_client_init = true;
    CHECK(!poll_failure(true));
    CHECK(delivered_status == HOST_FAILED_NO_MEMORY && delivered_kind == APP_DELIVERY_VALUES);
    reset();
    fail_manifest = true;
    poller_net_poll("probe", 0, 0, &method, &network_failed);
    CHECK(delivered_status == HOST_FAILED_NO_MEMORY && delivered_only_on_screen);
    reset();
    fail_manifest = true;
    poller_net_request("probe", &ask);
    CHECK(delivered_status == HOST_FAILED_NO_MEMORY && !delivered_only_on_screen);
    for (int authorization = 0; authorization <= 1; authorization++) {
        reset();
        manifest_json =
            "{\"hosts\":[\"example.test\"],\"polls\":[{\"url\":\"https://example.test/file\",\"every\":60}]}";
        json_only_authorization = authorization != 0;
        request_t     request = { .poll = { .url = "https://example.test/file" } };
        preparation_t preparation = { .request = &request, .only_listed_hosts = true };
        request.app_name = "probe";
        if (authorization) {
            events_call_blocking(prepare_in_host_loop, &preparation);
            CHECK(preparation.failure == 0);
        } else {
            CHECK(load_poll(&request, "probe", 0));
        }
        int allocations = json_allocations;
        CHECK(allocations > 0);
        for (int allocation = 1; allocation <= allocations; allocation++) {
            json_allocations = 0;
            fail_json_at = allocation;
            delivered_status = 0;
            errno = 0;
            if (authorization) {
                poller_net_request("probe", &ask);
            } else {
                poller_net_poll("probe", 0, 0, &method, &network_failed);
            }
            CHECK(delivered_status == HOST_FAILED_NO_MEMORY);
            CHECK(delivered_only_on_screen == !authorization);
        }
    }
    for (int failed = 0; failed < 2; failed++) {
        reset();
        manifest_json =
            "{\"hosts\":[\"{{first}}\",\"{{second}}\"],\"settings\":["
            "{\"key\":\"first\",\"title\":\"First\",\"type\":\"url\",\"default\":\"https://example.test\"},"
            "{\"key\":\"second\",\"title\":\"Second\",\"type\":\"url\",\"default\":\"https://other.test\"}]}";
        use_setting_defaults = true;
        fail_default_key = failed == 0 ? "first" : "second";
        poller_ask_t request = { .number = INT32_MAX,
                                 .url = failed == 0 ? "https://example.test/file"
                                                    : "https://other.test/file" };
        poller_net_request("probe", &request);
        CHECK(default_lookups == 2);
        CHECK(delivered_status == HOST_FAILED_NO_MEMORY && !delivered_only_on_screen);
        CHECK(cleanups == 0);
        default_lookups = 0;
        delivered_status = 0;
        fail_default_key = NULL;
        request.url = "https://example.test/file";
        poller_net_request("probe", &request);
        CHECK(default_lookups >= 1 && delivered_status == 200 && cleanups == 1);
    }
    reset();
    header_error = ESP_ERR_NO_MEM;
    manifest_json = "{\"polls\":[{\"url\":\"https://example.test/"
                    "file\",\"every\":60,\"headers\":{\"X-Test\":\"value\"}}]}";
    poller_net_poll("probe", 0, 0, &method, &network_failed);
    CHECK(delivered_status == HOST_FAILED_NO_MEMORY && delivered_only_on_screen && cleanups == 1);
    reset();
    fail_list_allocation = true;
    manifest_json =
        "{\"polls\":[{\"url\":\"https://example.test/file\",\"every\":60,\"pick\":[\"value[*]\"]}]}";
    poller_net_poll("probe", 0, 0, &method, &network_failed);
    CHECK(delivered_status == HOST_FAILED_NO_MEMORY && delivered_kind == APP_DELIVERY_VALUES);

    const int allocation_errors[] = {
        -0x7F00, /* MBEDTLS_ERR_SSL_ALLOC_FAILED */
        -0x2880, /* MBEDTLS_ERR_X509_ALLOC_FAILED */
        -0x3F80, /* MBEDTLS_ERR_PK_ALLOC_FAILED */
        -0x1180, /* MBEDTLS_ERR_PEM_ALLOC_FAILED */
        -0x6180, /* MBEDTLS_ERR_CIPHER_ALLOC_FAILED */
        -0x5180, /* MBEDTLS_ERR_MD_ALLOC_FAILED */
        -0x4D80, /* MBEDTLS_ERR_ECP_ALLOC_FAILED */
        -0x3400, /* MBEDTLS_ERR_DHM_ALLOC_FAILED */
        -0x0010, /* MBEDTLS_ERR_MPI_ALLOC_FAILED */
        -0x006A, /* MBEDTLS_ERR_ASN1_ALLOC_FAILED */
        -0x4310, /* RSA private-key operation with an MPI allocation failure. */
        -0x236A, /* X509 parsing with an ASN1 allocation failure. */
        -0x7F10, /* SSL allocation failure with an MPI error. */
    };
    for (int picked = 0; picked <= 1; picked++) {
        /* ESP-TLS reports the magnitude; also accept signed library errors. */
        for (int sign = -1; sign <= 1; sign += 2) {
            for (size_t i = 0; i < sizeof allocation_errors / sizeof allocation_errors[0]; i++) {
                reset();
                fail_open = true;
                tls_error_code = sign * allocation_errors[i];
                CHECK(!poll_failure(picked));
                CHECK(delivered_status == HOST_FAILED_NO_MEMORY);
                CHECK(cleanups == 1 && !mutex_taken);
            }
        }
        reset();
        fail_open = true;
        open_error = ESP_ERR_NO_MEM;
        CHECK(!poll_failure(picked));
        CHECK(delivered_status == HOST_FAILED_NO_MEMORY);
        reset();
        fail_open = true;
        tls_failure = ESP_ERR_NO_MEM;
        CHECK(!poll_failure(picked));
        CHECK(delivered_status == HOST_FAILED_NO_MEMORY);
        const int memory_errors[] = { ENOMEM, ENOBUFS };
        for (size_t i = 0; i < sizeof memory_errors / sizeof memory_errors[0]; i++) {
            reset();
            fail_open = true;
            socket_error = memory_errors[i];
            CHECK(!poll_failure(picked));
            CHECK(delivered_status == HOST_FAILED_NO_MEMORY);
        }
    }
}

static void test_poll_transport_failures(void)
{
    for (int picked = 0; picked <= 1; picked++) {
        reset();
        fail_open = true;
        online = false;
        CHECK(poll_failure(picked));
        CHECK(delivered_status == HOST_FAILED_NO_NETWORK);
        reset();
        fail_open = true;
        socket_error = ECONNREFUSED;
        CHECK(poll_failure(picked));
        CHECK(delivered_status == HOST_FAILED_NO_ANSWER);
        /* DNS and a broken TLS handshake both fail open without a socket errno. */
        reset();
        fail_open = true;
        CHECK(poll_failure(picked));
        CHECK(delivered_status == HOST_FAILED_NO_ANSWER);
        reset();
        fail_open = true;
        tls_error_code = -0x0050;
        CHECK(poll_failure(picked));
        CHECK(delivered_status == HOST_FAILED_NO_ANSWER);
        reset();
        header_failure = -ESP_ERR_HTTP_EAGAIN;
        CHECK(poll_failure(picked));
        CHECK(delivered_status == HOST_FAILED_TIMEOUT);
        reset();
        body_bytes = 0;
        content_length_override = (int64_t)body_bytes + 1; /* The wire answer is truncated. */
        read_failure = -1;
        CHECK(poll_failure(picked));
        CHECK(delivered_status == HOST_FAILED_NO_ANSWER);
        CHECK(!delivered_closing);
        reset();
        body_bytes = 0;
        content_length_override = (int64_t)body_bytes + 1;
        complete_body = false;
        read_failure = -1;
        CHECK(poll_failure(picked));
        CHECK(delivered_status == HOST_FAILED_NO_ANSWER);
        if (!picked) {
            CHECK(failed_before_first_with_type);
        }
        reset();
        body_bytes = 0;
        content_length_override = (int64_t)body_bytes + 1; /* The wire answer is truncated. */
        read_failure = -1;
        expire_read = true;
        CHECK(poll_failure(picked));
        CHECK(delivered_status == HOST_FAILED_TIMEOUT);
        reset();
        fail_open = true;
        tls_error_code = -X509_VERIFY_FAILED;
        CHECK(!poll_failure(picked));
        CHECK(delivered_status == HOST_FAILED_NOT_TRUSTED);
        reset();
        fail_open = true;
        certificate_flags = 1;
        CHECK(!poll_failure(picked));
        CHECK(delivered_status == HOST_FAILED_NOT_TRUSTED);
        const int refusals[] = { 401, 404, 429, 503 };
        for (size_t i = 0; i < sizeof refusals / sizeof refusals[0]; i++) {
            reset();
            response_status = refusals[i];
            CHECK(!poll_failure(picked));
            CHECK(delivered_status == refusals[i]);
        }
        reset();
        CHECK(!poll_failure(picked));
        CHECK(delivered_status == (picked ? HOST_FAILED_NO_ANSWER : 200));
    }
    reset();
    body_bytes = HOST_ANSWER_PIECES_MAX + HOST_DATA_CHUNK_MAX;
    content_length_override = (int64_t)body_bytes + 1; /* The wire answer is truncated. */
    read_failure = -1;
    CHECK(!poll_failure(false));
    CHECK(delivered_status == HOST_FAILED_TOO_LARGE);
    reset();
    manifest_json = "{\"polls\":[{\"url\":\"https://example.test/file\",\"every\":3600}]}";
    poller_net_poll_not_made("probe", 0, HOST_FAILED_NO_NETWORK);
    CHECK(delivered_only_on_screen && delivered_status == HOST_FAILED_NO_NETWORK);
}

static void test_successful_poll_delivery(void)
{
    for (int picked = 0; picked <= 1; picked++) {
        reset();
        mock_success = true;
        mock_picked = picked;
        body_bytes = sizeof MOCK_BODY - 1;
        CHECK(!poll_failure(picked));
        CHECK(delivered_replies == 1 && delivered_status == 200);
    }
}

/* No instance takes the rest of a streamed answer: it is not read further, and the delivery's own
 * bookkeeping receives its end. */
static void test_unwanted_rest_is_not_read(void)
{
    reset();
    body_bytes = 64 * HOST_DATA_CHUNK_MAX;
    refuse_rest = true;
    CHECK(!poll_failure(false));
    CHECK(read_calls == 2); /* the first piece, and the one read to determine whether it is the last */
    CHECK(delivered_pieces == 2 && last_flags == HOST_DATA_FAILED);
    CHECK(delivered_status == HOST_FAILED_NO_ANSWER && delivered_closing);

    reset();
    body_bytes = 8 * HOST_DATA_CHUNK_MAX;
    CHECK(!poll_failure(false));
    CHECK(delivered_pieces == 8 && last_flags == HOST_DATA_LAST && delivered_status == 200);
}

static void test_headers_refuse_slow_body(void)
{
    reset();
    response_status = 403;
    body_bytes = 1;
    content_length_override = (int64_t)body_bytes + 1;
    complete_body = false;
    read_failure = -1;
    expire_read = true;
    refuse_headers = true;
    CHECK(!poll_failure(false));
    CHECK(header_deliveries == 1 && read_calls == 0 && clock_ms == 0);
    CHECK(delivered_pieces == 1 && delivered_closing && last_flags == HOST_DATA_FAILED);
    CHECK(cleanups == 1 && !mutex_taken);

    /* Raw consumers accept the header probe and see their original failure sequence. */
    reset();
    response_status = 403;
    body_bytes = 1;
    content_length_override = (int64_t)body_bytes + 1;
    complete_body = false;
    read_failure = -1;
    expire_read = true;
    CHECK(!poll_failure(false));
    CHECK(header_deliveries == 1 && read_calls > 0);
    CHECK(delivered_pieces == 1 && last_flags == HOST_DATA_FAILED && !delivered_closing);
    CHECK(delivered_status == HOST_FAILED_TIMEOUT);
}

static void test_retry_after(void)
{
    reset();
    response_status = 503;
    retry_header = "300";
    CHECK(!poll_failure(false));
    CHECK(cooldown_calls == 1 && cooldown_seconds == 300);

    reset();
    response_status = 429;
    retry_header = "invalid";
    content_length_override = (int64_t)body_bytes + 1; /* The wire answer is truncated. */
    read_failure = -1;
    CHECK(!poll_failure(false));
    CHECK(cooldown_calls == 1 && cooldown_seconds == 60);

    reset();
    response_status = 503;
    CHECK(!poll_failure(true));
    CHECK(cooldown_calls == 0);
}

static void test_pick_mime_and_lengths(void)
{
    const int64_t lengths[] = { -1, 0, INT32_MAX, (int64_t)INT32_MAX + 1, INT64_MAX };
    for (size_t index = 0; index < sizeof lengths / sizeof lengths[0]; index++) {
        reset();
        content_length_override = lengths[index];
        content_type = "text/html";
        response_status = 503;
        body_bytes = 5;
        CHECK(!poll_failure(true));
        CHECK(delivered_kind == APP_DELIVERY_VALUES && delivered_status == 503);
        CHECK(delivered_length == (lengths[index] > 0 && lengths[index] <= INT32_MAX ? lengths[index] : -1));
    }
    reset();
    content_type = "text/plain";
    body_bytes = 0;
    CHECK(!poll_failure(true));
    CHECK(delivered_kind == APP_DELIVERY_VALUES && delivered_status == HOST_FAILED_NO_ANSWER);
}

static void test_retry_dates_and_raw_ownership(void)
{
    reset();
    wall_time = 1795780800;
    clock_reads = 0;
    request_t               request = { 0 };
    esp_http_client_event_t event = { .event_id = HTTP_EVENT_ON_HEADER,
                                      .user_data = &request,
                                      .header_key = "Content-Type",
                                      .header_value = "application/json" };
    CHECK(on_http_event(&event) == ESP_OK);
    wall_time += 10;
    event.header_key = "Retry-After";
    event.header_value = "Fri, 27 Nov 2026 12:01:00 GMT";
    CHECK(on_http_event(&event) == ESP_OK);
    CHECK(request.response.retry_after == 60 && clock_reads == 1);
    reset();
    wall_time = 1795780800;
    response_status = 429;
    retry_header = "Fri, 27 Nov 2026 12:01:00 GMT";
    CHECK(!poll_failure(false));
    CHECK(cooldown_seconds == 60 && cooldown_calls == 1);
    reset();
    response_status = 429;
    retry_header = "300";
    poller_ask_t raw = { .number = HOST_REQUEST_FIRST,
                         .method = HOST_HTTP_GET,
                         .url = "https://example.test/file" };
    poller_net_request("probe", &raw);
    CHECK(cooldown_calls == 0);
}

static void test_certificate_admission(void)
{
    static const uint8_t der[] = { 0x30, 3, 1, 2, 3 };
    mbedtls_x509_crt     certificate;
    mbedtls_x509_crt_init(&certificate);
    parsed_ca = true;
    CHECK(app_certificate_parse(&certificate, der, sizeof der));
    parsed_ca = false;
    CHECK(!app_certificate_parse(&certificate, der, sizeof der));
    parsed_ca = true;
    parsed_extra = true;
    CHECK(!app_certificate_parse(&certificate, der, sizeof der));
    parsed_extra = false;
    int                  before = certificate_parse_calls;
    static const uint8_t extra[] = { 0x30, 3, 1, 2, 3, 0 };
    CHECK(!app_certificate_parse(&certificate, extra, sizeof extra));
    CHECK(!app_certificate_parse(&certificate, der, sizeof der - 1));
    CHECK(certificate_parse_calls == before);
}

static void connection_request(const char *app, const char *url, const char *header)
{
    request_t *request = calloc(1, sizeof *request);
    CHECK(request != NULL);
    if (request == NULL) {
        return;
    }
    strlcpy(request->poll.url, url, sizeof request->poll.url);
    if (header != NULL) {
        request->poll.header_count = 1;
        strlcpy(request->poll.headers[0].name, "Authorization", sizeof request->poll.headers[0].name);
        strlcpy(request->poll.headers[0].value, header, sizeof request->poll.headers[0].value);
    }
    body_bytes = 12;
    poller_session_perform(request, app, 16, HOST_HTTP_GET, NULL, 0, false);
    free(request);
}

static bool test_answer_was_delivered(void)
{
    return !lost_answer;
}

static void connection_tests(void)
{
    reset();
    persistent_connection = true;
    test_socket = 42;
    connection_request("probe", "https://example.test/file", "first-token");
    CHECK(cleanups == 0 && s_kept.client != NULL && s_cut.socket == -1);
    CHECK(active_client.user_data == NULL);
    CHECK(poller_session_connection_left_ms() == KEEP_CONNECTION_MS);
    clock_ms += 1000;
    connection_request("probe", "https://example.test/next?q=1", NULL);
    CHECK(client_inits == 1 && opens == 2 && cleanups == 0);
    CHECK(connected_events == 1 && disconnected_events == 0);
    CHECK_STR(client_url, "https://example.test/next?q=1");
    CHECK(client_header_count == 2);
    CHECK_STR(client_headers[0].name, "Host");
    CHECK_STR(client_headers[1].name, "User-Agent");
    CHECK(active_client.timeout_ms == REQUEST_TIMEOUT_MS && active_client.method == HTTP_METHOD_GET);
    clock_ms += KEEP_CONNECTION_MS - 1;
    CHECK(poller_session_connection_left_ms() == 1 && cleanups == 0);
    clock_ms++;
    CHECK(poller_session_connection_left_ms() == -1 && cleanups == 1);

    for (int stale = 0; stale < 4; stale++) {
        reset();
        persistent_connection = true;
        test_socket = 42;
        connection_request("probe", "https://example.test/file", NULL);
        stale_open = stale == 0;
        stale_headers = stale != 0;
        partial_headers = stale == 2;
        completed_header = stale == 3;
        bool started = completed_header;
        int  before = delivered_pieces;
        connection_request("probe", "https://example.test/file", NULL);
        CHECK(delivered_pieces == before + 1);
        CHECK(client_inits == (started ? 1 : 2));
        CHECK(opens == (started ? 2 : 3));
        CHECK(delivered_status == (started ? HOST_FAILED_NO_ANSWER : 200));
        CHECK(s_cut.socket == -1);
        CHECK(connected_events == (started ? 1 : 2));
    }
    for (int cause = 0; cause < 6; cause++) {
        reset();
        persistent_connection = true;
        test_socket = 42;
        connection_request("probe", "https://example.test/file", NULL);
        if (cause == 0) {
            poller_session_invalidate();
        }
        if (cause == 1) {
            online = false;
        }
        if (cause < 2) {
            CHECK(poller_session_connection_left_ms() == -1 && cleanups == 1);
        } else if (cause == 2) {
            connection_request("other", "https://example.test/file", NULL);
            CHECK(cleanups == 1 && client_inits == 2);
        } else if (cause == 3) {
            connection_request("probe", "http://example.test:443/file", NULL);
            CHECK(cleanups == 1 && client_inits == 2);
        } else if (cause == 4) {
            change_during_delivery = true;
            connection_request("probe", "https://example.test/file", NULL);
            CHECK(s_kept.client == NULL && cleanups == 1);
        } else {
            int status;
            poller_session_fetch("https://example.test/file", 100, take, &received, &status);
            CHECK(cleanups == 2 && s_kept.client == NULL);
        }
    }
    for (int failure = 0; failure < 5; failure++) {
        reset();
        persistent_connection = true;
        test_socket = 42;
        connection_request("probe", "https://example.test/file", NULL);
        if (failure == 0) {
            expire_open = true;
        }
        if (failure == 1) {
            stale_headers = fail_fresh = true;
        }
        if (failure == 2) {
            stale_headers = true;
            stale_wait_ms = REQUEST_WITH_REDIRECTS_MS - 1;
        }
        if (failure == 3) {
            content_length_override = 13; /* connection_request supplies twelve bytes. */
            complete_body = false;
            read_failure = -1;
        }
        if (failure == 4) {
            lost_answer = true;
        }
        int deliveries_before = delivered_pieces;
        connection_request("probe", "https://example.test/file", NULL);
        CHECK(delivered_pieces == deliveries_before + 1);
        CHECK(s_cut.socket == -1);
        if (failure == 0) {
            CHECK(shutdowns == 1 && opens == 2 && client_inits == 1);
            CHECK(s_kept.client == NULL);
        } else if (failure == 1) {
            CHECK(opens == 3 && client_inits == 2 && s_kept.client == NULL);
        } else if (failure == 2) {
            CHECK(opens == 3 && client_inits == 2 && fresh_timeout_ms == 1);
            CHECK(fresh_deadline_ms == REQUEST_WITH_REDIRECTS_MS);
        } else {
            CHECK(s_kept.client == NULL);
        }
    }
    reset();
    persistent_connection = true;
    test_socket = 42;
    mock_success = mock_picked = true;
    body_bytes = sizeof MOCK_BODY - 1;
    CHECK(!poll_failure(true));
    CHECK(s_kept.client != NULL && cleanups == 0 && delivered_replies == 1);
    body_bytes = sizeof MOCK_BODY - 1;
    CHECK(!poll_failure(true));
    CHECK(client_inits == 1 && opens == 2 && delivered_replies == 2);
    reset();
    persistent_connection = true;
    response_status = 301;
    next_location = "https://example.test/redirected";
    connection_request("probe", "https://example.test/file", "token");
    CHECK(opens == 2 && cleanups == 1 && s_kept.client == NULL);
    CHECK(connected_events == 2 && disconnected_events == 2);
    reset();
    persistent_connection = true;
    refuse_rest = true;
    body_bytes = HOST_DATA_CHUNK_MAX * 3;
    request_t *request = calloc(1, sizeof *request);
    CHECK(request != NULL);
    if (request == NULL) {
        return;
    }
    strlcpy(request->poll.url, "https://example.test/file", sizeof request->poll.url);
    poller_session_perform(request, "probe", 16, HOST_HTTP_GET, NULL, 0, false);
    CHECK(s_kept.client == NULL && cleanups == 1);
    free(request);
    reset();
}

/* The transport of a TCP exchange is tested with real sockets in test_poller_tcp; here it is a
 * script, and the session around it is the real one. */
static struct {
    int         calls;
    char        name[64];
    int         port, data_length, quiet_ms, listen_ms, connect_ms;
    size_t      answer_max;
    uint8_t     first_byte;
    int         result;      /* what the transport returns */
    int         pieces;      /* whole pieces it delivers before the last */
    const char *last;        /* the bytes of its last piece */
    bool        was_refused; /* a piece was not wanted */
} tcp;

int poller_tcp_exchange(const poller_tcp_exchange_t *exchange)
{
    tcp.calls++;
    strlcpy(tcp.name, exchange->name, sizeof tcp.name);
    tcp.port = exchange->port;
    tcp.data_length = exchange->data_length;
    tcp.first_byte = exchange->data_length > 0 ? exchange->data[0] : 0;
    tcp.quiet_ms = exchange->quiet_ms;
    tcp.listen_ms = exchange->listen_ms;
    tcp.connect_ms = exchange->connect_ms;
    tcp.answer_max = exchange->answer_max;
    CHECK(exchange->piece != NULL && exchange->next != NULL && exchange->piece != exchange->next);
    CHECK(exchange->now_ms != NULL && clients_alive == 0);
    if (tcp.result != POLLER_TCP_DONE) {
        return tcp.result;
    }
    int flags = HOST_DATA_FIRST;
    for (int i = 0; i < tcp.pieces; i++) {
        memset(exchange->piece, 'x', HOST_DATA_CHUNK_MAX);
        if (!exchange->deliver(exchange->context, exchange->piece, HOST_DATA_CHUNK_MAX, flags)) {
            tcp.was_refused = true;
            return POLLER_TCP_UNWANTED;
        }
        flags = 0;
    }
    size_t length = strlen(tcp.last);
    memcpy(exchange->piece, tcp.last, length);
    exchange->deliver(exchange->context, exchange->piece, length, flags | HOST_DATA_LAST);
    return POLLER_TCP_DONE;
}

static void exchange(const char *address)
{
    static const uint8_t DATA[] = { 0x3C, 0x01, 0x00, 0x14 };
    poller_ask_t         ask = { .number = HOST_REQUEST_FIRST + 3,
                                 .method = APP_REQUEST_TCP,
                                 .url = address,
                                 .body = DATA,
                                 .body_length = sizeof DATA,
                                 .quiet_ms = 300,
                                 .listen_ms = 2000 };
    memset(&tcp, 0, sizeof tcp);
    tcp.last = "pong";
    tcp.result = tcp_script_result;
    tcp.pieces = tcp_script_pieces;
    poller_net_request("probe", &ask);
}

static void test_tcp_exchange(void)
{
    static const char NODE[] = "{\"hosts\":[\"192.168.1.61:5000\",\"example.test\",\"{{node}}\"],"
                               "\"format\":\"json\","
                               "\"settings\":[{\"key\":\"node\",\"type\":\"url\",\"title\":\"Node\","
                               "\"default\":\"tcp://mesh.test:5000\"}]}";
    /* The address, the bytes and both times reach the transport; the answer is one whole raw
     * piece with status 0, no length and no document format, whatever the manifest's. */
    reset();
    manifest_json = NODE;
    exchange("tcp://192.168.1.61:5000");
    CHECK(tcp.calls == 1 && tcp.port == 5000 && tcp.data_length == 4 && tcp.first_byte == 0x3C);
    CHECK_STR(tcp.name, "192.168.1.61");
    CHECK(tcp.quiet_ms == 300 && tcp.listen_ms == 2000);
    CHECK(tcp.connect_ms == HOST_TCP_CONNECT_MS && tcp.answer_max == HOST_TCP_ANSWER_MAX);
    CHECK(delivered_pieces == 1 && last_flags == (HOST_DATA_FIRST | HOST_DATA_LAST));
    CHECK(delivered_status == 0 && delivered_length == -1 && delivered_kind == APP_DELIVERY_PIECE);
    CHECK(tcp_delivered_format == HOST_FORMAT_RAW && !delivered_closing);
    /* A setting that holds a TCP address authorizes it. */
    reset();
    manifest_json = NODE;
    use_setting_defaults = true;
    exchange("tcp://mesh.test:5000");
    CHECK(tcp.calls == 1 && tcp.port == 5000 && delivered_pieces == 1);
    CHECK_STR(tcp.name, "mesh.test");
    /* Another port, a host listed without a port, and a destination no longer authorized when the
     * exchange is made are refused before any connection. */
    static const char *const REFUSED[] = { "tcp://192.168.1.61:5001", "tcp://example.test:80",
                                           "tcp://mesh.test:5000" };
    for (size_t i = 0; i < sizeof REFUSED / sizeof REFUSED[0]; i++) {
        reset();
        manifest_json = NODE;
        exchange(REFUSED[i]);
        CHECK(tcp.calls == 0 && delivered_pieces == 1 && last_flags == HOST_DATA_FAILED);
        CHECK(delivered_status == HOST_FAILED_NOT_ALLOWED);
        /* Never a document, whatever the manifest's format. */
        CHECK(tcp_delivered_format == HOST_FORMAT_RAW);
    }
    /* A URL is no address of an exchange, and a TCP address no URL of a request. */
    reset();
    manifest_json = NODE;
    exchange("http://example.test/");
    CHECK(tcp.calls == 0 && delivered_status == HOST_FAILED_NOT_READY && last_flags == HOST_DATA_FAILED);
    CHECK(tcp_delivered_format == HOST_FORMAT_RAW);
    reset();
    manifest_json = NODE;
    poller_ask_t request = { .number = HOST_REQUEST_FIRST,
                             .method = HOST_HTTP_GET,
                             .url = "tcp://192.168.1.61:5000" };
    poller_net_request("probe", &request);
    CHECK(tcp.calls == 0 && opens == 0 && delivered_status == HOST_FAILED_NOT_READY);
    /* Nor is a TCP address with a path after it: no list entry allows it, and it is never opened. */
    reset();
    manifest_json = NODE;
    poller_ask_t with_path = { .number = HOST_REQUEST_FIRST,
                               .method = HOST_HTTP_GET,
                               .url = "tcp://192.168.1.61:5000/status" };
    poller_net_request("probe", &with_path);
    CHECK(tcp.calls == 0 && opens == 0 && delivered_status == HOST_FAILED_NOT_ALLOWED);
    /* Several pieces: the first is marked first, the last last. */
    reset();
    manifest_json = NODE;
    tcp_script_pieces = 2;
    exchange("tcp://192.168.1.61:5000");
    CHECK(delivered_pieces == 3 && last_flags == HOST_DATA_LAST && delivered_status == 0);
    /* The rest is not wanted: the answer is closed for the instance that was receiving it. */
    reset();
    manifest_json = NODE;
    tcp_script_pieces = 2;
    refuse_rest = true;
    exchange("tcp://192.168.1.61:5000");
    CHECK(tcp.was_refused && delivered_closing && last_flags == HOST_DATA_FAILED);
    CHECK(delivered_status == HOST_FAILED_NO_ANSWER);
    /* Failures of the transport are delivered as they are; without a network, no answer is no
     * network. */
    static const int FAILURES[] = { HOST_FAILED_NO_ANSWER, HOST_FAILED_TIMEOUT, HOST_FAILED_TOO_LARGE,
                                    HOST_FAILED_NO_MEMORY };
    for (size_t i = 0; i < sizeof FAILURES / sizeof FAILURES[0]; i++) {
        reset();
        manifest_json = NODE;
        tcp_script_result = FAILURES[i];
        exchange("tcp://192.168.1.61:5000");
        CHECK(tcp.calls == 1 && delivered_pieces == 1 && last_flags == HOST_DATA_FAILED);
        CHECK(delivered_status == FAILURES[i] && !delivered_closing);
        CHECK(tcp_delivered_format == HOST_FORMAT_RAW);
    }
    reset();
    manifest_json = NODE;
    tcp_script_result = HOST_FAILED_NO_ANSWER;
    online = false;
    exchange("tcp://192.168.1.61:5000");
    CHECK(delivered_status == HOST_FAILED_NO_NETWORK);
    /* A kept HTTP connection gives way to the exchange. */
    reset();
    manifest_json = "{\"hosts\":[\"192.168.1.61:5000\",\"example.test\"]}";
    persistent_connection = true;
    body_bytes = 17;
    poller_ask_t kept = { .number = HOST_REQUEST_FIRST,
                          .method = HOST_HTTP_GET,
                          .url = "https://example.test/a" };
    poller_net_request("probe", &kept);
    CHECK(clients_alive == 1);
    exchange("tcp://192.168.1.61:5000");
    CHECK(tcp.calls == 1 && clients_alive == 0);
    /* An HTTP answer never turns a request into an exchange: a redirect to a TCP address is
     * refused although the manifest lists that host and port. */
    reset();
    manifest_json = "{\"hosts\":[\"192.168.1.61:5000\",\"example.test\"]}";
    response_status = 302;
    next_location = "tcp://192.168.1.61:5000";
    poller_ask_t redirected = { .number = HOST_REQUEST_FIRST,
                                .method = HOST_HTTP_GET,
                                .url = "http://example.test/a" };
    poller_net_request("probe", &redirected);
    CHECK(opens == 1 && delivered_status == HOST_FAILED_NOT_ALLOWED);
    /* No memory for the request itself. */
    reset();
    manifest_json = NODE;
    fail_request_allocation = true;
    exchange("tcp://192.168.1.61:5000");
    CHECK(tcp.calls == 0 && delivered_status == HOST_FAILED_NO_MEMORY);
}

int main(void)
{
    test_certificate_admission();
    const poller_net_host_t host = { .deliver = deliver,
                                     .retry_after = record_retry_after,
                                     .answer_was_delivered = test_answer_was_delivered };
    poller_net_start(&host);
    test_http_client_contract();
    test_pick_mime_and_lengths();
    test_poll_memory_failures();
    test_poll_transport_failures();
    test_retry_after();
    test_retry_dates_and_raw_ownership();
    test_headers_refuse_slow_body();
    test_unwanted_rest_is_not_read();
    test_successful_poll_delivery();
    test_tcp_exchange();
    int status;
    reset();
    CHECK(fetch(4096, &status));
    CHECK(status == 200 && received == HOST_DATA_CHUNK_MAX + 17);
    reset();
    content_length_override = (int64_t)body_bytes + 1; /* The wire answer is truncated. */
    read_failure = -1;
    CHECK(!fetch(4096, &status));
    CHECK(status == HOST_FAILED_NO_ANSWER);
    CHECK(received == HOST_DATA_CHUNK_MAX && consumer_calls == 1);
    reset();
    body_bytes = 17;
    content_length_override = (int64_t)body_bytes + 1; /* The wire answer is truncated. */
    read_failure = -1;
    CHECK(!fetch(4096, &status));
    CHECK(status == HOST_FAILED_NO_ANSWER && consumer_calls == 0);
    reset();
    content_length_override = (int64_t)body_bytes + 1; /* The wire answer is truncated. */
    read_failure = -1;
    expire_read = true;
    CHECK(!fetch(4096, &status));
    CHECK(status == HOST_FAILED_TIMEOUT);
    reset();
    consumer_accepts = false;
    content_length_override = (int64_t)body_bytes + 1; /* The wire answer is truncated. */
    read_failure = -1;
    CHECK(!fetch(4096, &status));
    CHECK(status == 200 && consumer_calls == 1 && read_calls == 1);
    reset();
    CHECK(!fetch(16, &status));
    CHECK(status == 200 && consumer_calls == 0);
    reset();
    response_status = 404;
    CHECK(!fetch(4096, &status));
    CHECK(status == 404 && read_calls == 0);
    reset();
    response_status = 503;
    CHECK(!fetch(4096, &status));
    CHECK(status == 503 && read_calls == 0);
    reset();
    fail_open = true;
    CHECK(!fetch(4096, &status));
    CHECK(status == 0 && read_calls == 0);
    connection_tests();
    REPORT();
}
