/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "poller_session.h"
#include "poller_deliver.h"
#include "app_certificate.h"
#include "poll_transport.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lwip/sockets.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"

#include "app_kv.h"
#include "app_store.h"
#include "events.h"
#include "host_api.h"
#include "storage.h"
#include "text_template.h"
#include "wifi.h"
#include "units.h"

/* One HTTP session with its cut watchdog and application trust, on the poller's task. */
static const char *SESSION_TAG = "poller";

#define REQUEST_TIMEOUT_MS        15000
#define REQUEST_WITH_REDIRECTS_MS (2 * REQUEST_TIMEOUT_MS) /* the request and its redirects */
#define USER_AGENT                "perinkpheral"
#define FIRMWARE_WITHIN_MS        (5 * MS_PER_MINUTE)

int64_t poller_session_now_ms(void)
{
    return esp_timer_get_time() / US_PER_MS;
}

/* Request deadline, enforced from outside the client.
 * The client's loops read as long as bytes keep coming and each read waits only its own
 * timeout, so a peer could hold the device's only request and the radio indefinitely.
 * A timer shuts the connection's socket at the deadline and every read under way or
 * to come fails. The socket is released before anything that may close it, so a
 * descriptor number reused by another connection is never shut. The TLS handshake is
 * not covered: esp-tls gives no socket until it has ended. */
static struct {
    SemaphoreHandle_t  lock;
    esp_timer_handle_t timer;
    int                socket; /* the open connection's; -1 for none */
    int64_t            by_ms;  /* only the poller's task sets it */
} s_cut = { .socket = -1 };

static void abort_if_late(void *unused)
{
    (void)unused;
    xSemaphoreTake(s_cut.lock, portMAX_DELAY);
    /* A timer that fired late for the previous request finds a later deadline. */
    if (s_cut.socket >= 0 && poller_session_now_ms() >= s_cut.by_ms) {
        shutdown(s_cut.socket, SHUT_RDWR);
        s_cut.socket = -1;
    }
    xSemaphoreGive(s_cut.lock);
}

/* Sets the deadline of the request in hand to `by_ms`. */
void poller_session_abort_at(int64_t by_ms)
{
    esp_timer_stop(s_cut.timer);
    xSemaphoreTake(s_cut.lock, portMAX_DELAY);
    s_cut.by_ms = by_ms;
    xSemaphoreGive(s_cut.lock);
    int64_t in_ms = by_ms - poller_session_now_ms();
    esp_timer_start_once(s_cut.timer, (uint64_t)(in_ms > 0 ? in_ms : 0) * US_PER_MS);
}

/* Registers the open connection's socket as the one to shut. */
static void watch_socket(esp_http_client_handle_t client)
{
    int socket = esp_http_client_get_socket(client);
    xSemaphoreTake(s_cut.lock, portMAX_DELAY);
    s_cut.socket = socket;
    xSemaphoreGive(s_cut.lock);
    abort_if_late(NULL); /* the deadline passed while the connection was opening */
}

/* Releases the socket; called before the client may close the connection. */
void poller_session_unwatch(void)
{
    xSemaphoreTake(s_cut.lock, portMAX_DELAY);
    s_cut.socket = -1;
    xSemaphoreGive(s_cut.lock);
}

/* The request is over: no socket to shut, no timer to wake the chip from sleep. */
static void stop_watchdog(void)
{
    poller_session_unwatch();
    esp_timer_stop(s_cut.timer);
}

static bool is_late(void)
{
    return poller_session_now_ms() >= s_cut.by_ms;
}

void poller_session_start(void)
{
    s_cut.lock = xSemaphoreCreateMutex();
    configASSERT(s_cut.lock != NULL);
    const esp_timer_create_args_t timer = { .callback = abort_if_late, .name = "poll-cut" };
    ESP_ERROR_CHECK(esp_timer_create(&timer, &s_cut.timer));
}

/* Template value: the current item for the key of the list the poll iterates; the
 * stored value for any other key. */
static bool request_value_of(void *context, const char *key, char *value, size_t value_size)
{
    const request_t *request = context;
    if (request->poll.each_key[0] != '\0' && strcmp(key, request->poll.each_key) == 0) {
        return strlcpy(value, request->item, value_size) < value_size;
    }
    return poller_net_setting_of((void *)request->app_name, key, value, value_size);
}

static const esp_http_client_method_t METHODS[] = {
    [HOST_HTTP_GET] = HTTP_METHOD_GET,           [HOST_HTTP_POST] = HTTP_METHOD_POST,
    [HOST_HTTP_PUT] = HTTP_METHOD_PUT,           [HOST_HTTP_DELETE] = HTTP_METHOD_DELETE,
    [HOST_HTTP_PATCH] = HTTP_METHOD_PATCH,       [HOST_HTTP_HEAD] = HTTP_METHOD_HEAD,
    [HOST_HTTP_PROPFIND] = HTTP_METHOD_PROPFIND, [HOST_HTTP_REPORT] = HTTP_METHOD_REPORT,
};

static esp_err_t on_http_event(esp_http_client_event_t *event)
{
    request_t          *request = event->user_data;
    host_answer_info_t *response = &request->response;
    if (event->event_id == HTTP_EVENT_ON_HEADER) {
        if (!request->response_time_captured) {
            request->response_time = (int64_t)time(NULL);
            request->response_time_captured = true;
        }
        answer_info_header(response, event->header_key, event->header_value, request->response_time);
        answer_headers_add(&request->headers, event->header_key, event->header_value);
    }
    return ESP_OK;
}

/* Certificate authorities of an application: "certificates" in its manifest, files of its
 * package. They apply to its own requests only, are loaded for the request under way and
 * freed after it. Requests run one at a time, so one chain exists at a time. A chain they
 * do not vouch for is still judged by the esp_crt_bundle check, which runs after them. */
static mbedtls_x509_crt s_trusted;
static bool             s_has_trusted;

static void trust_clear(void)
{
    if (s_has_trusted) {
        mbedtls_x509_crt_free(&s_trusted);
        s_has_trusted = false;
    }
}

static void trust_of(const char *app_name)
{
    trust_clear();
    char *manifest = app_store_read_manifest(STORAGE_APPS_ROOT, app_name);
    if (manifest == NULL) {
        return;
    }
    char files[MANIFEST_CERTIFICATES_MAX][MANIFEST_FILE_NAME_MAX + 1];
    int  count = app_manifest_certificates(manifest, files, MANIFEST_CERTIFICATES_MAX);
    free(manifest);
    if (count <= 0) {
        return;
    }
    mbedtls_x509_crt_init(&s_trusted);
    for (int i = 0; i < count; i++) {
        long size = app_store_file_size(STORAGE_APPS_ROOT, app_name, files[i]);
        /* PEM is read with its terminating zero, DER is not. */
        uint8_t *bytes = size > 0 && size <= MANIFEST_CERTIFICATE_MAX_BYTES ? malloc((size_t)size + 1) : NULL;
        if (bytes == NULL ||
            app_store_read_file(STORAGE_APPS_ROOT, app_name, files[i], 0, bytes, (size_t)size) != size) {
            ESP_LOGW(SESSION_TAG, "%s: certificate %s cannot be read", app_name, files[i]);
            free(bytes);
            continue;
        }
        bytes[size] = '\0';
        mbedtls_x509_crt certificate;
        mbedtls_x509_crt_init(&certificate);
        bool valid = app_certificate_parse(&certificate, bytes, (size_t)size);
        free(bytes);
        if (valid) {
            valid = mbedtls_x509_crt_parse_der(&s_trusted, certificate.raw.p, certificate.raw.len) == 0;
        }
        mbedtls_x509_crt_free(&certificate);
        if (!valid) {
            ESP_LOGW(SESSION_TAG, "%s: certificate %s is not exactly one CA", app_name, files[i]);
            continue;
        }
        s_has_trusted = true;
    }
    if (!s_has_trusted) {
        mbedtls_x509_crt_free(&s_trusted);
    }
}

/* Trusts the esp_crt_bundle set plus the application's own roots. */
static esp_err_t attach_trust(void *conf)
{
    esp_err_t err = esp_crt_bundle_attach(conf);
    if (err == ESP_OK && conf != NULL && s_has_trusted) {
        /* Replaces the placeholder chain left by the bundle: what these roots vouch for
         * passes, the rest is judged by the bundle's own check. */
        mbedtls_ssl_conf_ca_chain((mbedtls_ssl_config *)conf, &s_trusted, NULL);
    }
    return err;
}

/* The main event loop is the sole writer of application KV values. Expanding the URL,
 * authorizing it and expanding headers and body in one call gives the request one
 * settings snapshot, including multi-key page saves. */
typedef struct {
    request_t *request;
    bool       only_listed_hosts;
    int        failure;
} preparation_t;

static void prepare_in_host_loop(void *argument)
{
    preparation_t *preparation = argument;
    request_t     *request = preparation->request;
    errno = 0;
    char *manifest = preparation->only_listed_hosts
                         ? app_store_read_manifest(STORAGE_APPS_ROOT, request->app_name)
                         : NULL;
    if (preparation->only_listed_hosts && manifest == NULL) {
        preparation->failure = errno == ENOMEM ? HOST_FAILED_NO_MEMORY : HOST_FAILED_NOT_ALLOWED;
        return;
    }
    text_request_result_t result = text_template_prepare_request(&request->poll, manifest, request_value_of,
                                                                 request, request->url, sizeof request->url);
    free(manifest);
    preparation->failure = result == TEXT_REQUEST_READY         ? 0
                           : result == TEXT_REQUEST_NOT_ALLOWED ? HOST_FAILED_NOT_ALLOWED
                           : result == TEXT_REQUEST_NO_MEMORY   ? HOST_FAILED_NO_MEMORY
                                                                : HOST_FAILED_NOT_READY;
}

static int prepare(request_t *request, const char *app_name, int method, bool only_listed_hosts,
                   esp_http_client_handle_t *client)
{
    request->app_name = app_name;
    preparation_t preparation = { .request = request, .only_listed_hosts = only_listed_hosts };
    events_call_blocking(prepare_in_host_loop, &preparation);
    if (preparation.failure != 0) {
        return preparation.failure;
    }
    esp_http_client_config_t config = {
        .url = request->url,
        .method = METHODS[method],
        .timeout_ms = REQUEST_TIMEOUT_MS,
        .crt_bundle_attach = attach_trust,
        .user_agent = USER_AGENT,
        .buffer_size = HOST_DATA_CHUNK_MAX,
        .event_handler = on_http_event,
        .user_data = request,
    };
    *client = esp_http_client_init(&config);
    if (*client == NULL) {
        return HOST_FAILED_NO_MEMORY;
    }
    for (int i = 0; i < request->poll.header_count; i++) {
        const app_header_t *header = &request->poll.headers[i];
        esp_err_t           result = esp_http_client_set_header(*client, header->name, header->value);
        if (result != ESP_OK) {
            esp_http_client_cleanup(*client);
            *client = NULL;
            return result == ESP_ERR_NO_MEM ? HOST_FAILED_NO_MEMORY : HOST_FAILED_NOT_READY;
        }
    }
    return 0;
}

/* Reads up to a whole piece; less only at the end of the answer.
 * Negative when the connection broke, READ_TOO_LONG past the answer's deadline. */
int poller_session_read_piece(esp_http_client_handle_t client, uint8_t *piece)
{
    int length = 0;
    while (length < HOST_DATA_CHUNK_MAX) {
        /* Every read may wait its own timeout, so the deadline is checked before each. */
        if (is_late()) {
            return READ_TOO_LONG;
        }
        int count = esp_http_client_read(client, (char *)piece + length, HOST_DATA_CHUNK_MAX - length);
        if (count < 0) {
            return is_late() ? READ_TOO_LONG : count;
        }
        if (count == 0) {
            break;
        }
        length += count;
    }
    return length;
}

#define REDIRECTS_MAX 3

/* Closes the connection on an unwanted answer: body bytes the client read with the
 * headers would otherwise surface in front of the next answer. */
static void discard_answer(esp_http_client_handle_t client)
{
    poller_session_unwatch();
    esp_http_client_clear_response_buffer(client);
    esp_http_client_close(client);
}

typedef enum {
    REDIRECT_NONE,     /* the answer is final */
    REDIRECT_FOLLOWED, /* the client points to the new address and is closed */
    REDIRECT_REFUSED,  /* to a host the application may not request */
} redirect_t;

/* Points the client at the redirect target. A request of the application's own stays
 * inside the manifest's "hosts". Application headers (typically a token) are meant for
 * the named host and are removed on a different host or a downgrade from TLS. */
static redirect_t follow_redirect(request_t *request, esp_http_client_handle_t client, const char *app_name,
                                  bool only_listed_hosts)
{
    bool from_https = esp_http_client_get_transport_type(client) == HTTP_TRANSPORT_OVER_SSL;
    poller_session_unwatch(); /* a redirect to another host closes the connection */
    if (esp_http_client_set_redirection(client) != ESP_OK) {
        watch_socket(client); /* its body is read as the answer */
        return REDIRECT_NONE; /* no Location, or one too long to read */
    }
    char *next_url = (char *)request->piece;
    if (esp_http_client_get_url(client, next_url, sizeof request->piece) != ESP_OK) {
        return REDIRECT_REFUSED;
    }
    if (poll_redirect_needs_authorization(only_listed_hosts, request->url, next_url)) {
        char *manifest = app_store_read_manifest(STORAGE_APPS_ROOT, app_name);
        bool  allowed = manifest != NULL &&
                        app_manifest_allows_url(manifest, next_url, poller_net_setting_of, (void *)app_name);
        free(manifest);
        if (!allowed) {
            return REDIRECT_REFUSED;
        }
    }
    if (!app_manifest_redirect_keeps_headers(request->url, next_url, from_https)) {
        for (int i = 0; i < request->poll.header_count; i++) {
            esp_http_client_delete_header(client, request->poll.headers[i].name);
        }
    }
    discard_answer(client);
    return REDIRECT_FOLLOWED;
}

/* Waits for the answer's headers. A server that accepts the connection and stays silent
 * is a timeout, which the client reports as "again". */
static esp_err_t headers_or_why_not(esp_http_client_handle_t client, request_t *request)
{
    /* Redirects may reuse a connection: reset per response, not per connection. */
    memset(&request->response, 0, sizeof request->response);
    answer_headers_reset(&request->headers);
    request->response_time_captured = false;
    int64_t length = esp_http_client_fetch_headers(client);
    if (length == -ESP_ERR_HTTP_EAGAIN || (length < 0 && is_late())) {
        return ESP_ERR_TIMEOUT;
    }
    return length < 0 ? ESP_FAIL : ESP_OK;
}

/* Maps a failed request to the HOST_FAILED_* code the application receives. */
static int failure_reason(esp_http_client_handle_t client, esp_err_t err)
{
    int       tls_error = 0, certificate_flags = 0;
    esp_err_t tls_failure = esp_http_client_get_and_clear_last_tls_error(client, &tls_error,
                                                                         &certificate_flags);
    int       tls_code = tls_error < 0 ? -tls_error : tls_error;
    int       socket_error = esp_http_client_get_errno(client);
    if (err == ESP_ERR_NO_MEM || tls_failure == ESP_ERR_NO_MEM ||
        poll_transport_needs_memory(tls_code, socket_error)) {
        return HOST_FAILED_NO_MEMORY;
    }
    return poll_transport_failure(tls_code, certificate_flags, socket_error, wifi_is_online(),
                                  err == ESP_ERR_TIMEOUT);
}

/* Makes the request described by request->poll and delivers the answer to the
 * application under `number`. `only_listed_hosts`: a request of the application's own,
 * which a redirect must not take out of its manifest's "hosts". */
static void send_request(request_t *request, const char *app_name, int number, int method,
                         const uint8_t *body, int body_length, bool only_listed_hosts);

void poller_session_perform(request_t *request, const char *app_name, int number, int method,
                            const uint8_t *body, int body_length, bool only_listed_hosts)
{
    trust_of(app_name);
    send_request(request, app_name, number, method, body, body_length, only_listed_hosts);
    trust_clear();
}

static void send_request(request_t *request, const char *app_name, int number, int method,
                         const uint8_t *body, int body_length, bool only_listed_hosts)
{
    bool                     wants_values = request->poll.pick_count > 0;
    esp_http_client_handle_t client = NULL;
    int preparation_failure = prepare(request, app_name, method, only_listed_hosts, &client);
    if (preparation_failure != 0) {
        /* Usually a setting not set yet; the failure is delivered so that the application can
         * show what it waits for. */
        ESP_LOGI(SESSION_TAG, "%s/%d: cannot be asked yet", app_name, number);
        poller_deliver_failure_to(app_name, number, wants_values, preparation_failure,
                                  !only_listed_hosts && preparation_failure == HOST_FAILED_NO_MEMORY);
        return;
    }
    int64_t started_ms = poller_session_now_ms();
    poller_session_abort_at(started_ms + REQUEST_WITH_REDIRECTS_MS);
    if (!only_listed_hosts) {
        body = (const uint8_t *)request->poll.body;
        body_length = (int)strlen(request->poll.body);
    }
    esp_err_t err = esp_http_client_open(client, body_length);
    if (err == ESP_OK) {
        watch_socket(client);
    }
    if (err == ESP_OK && body_length > 0 &&
        esp_http_client_write(client, (const char *)body, body_length) != body_length) {
        err = ESP_FAIL;
    }
    int http_status = 0;
    if (err == ESP_OK) {
        err = headers_or_why_not(client, request);
        http_status = esp_http_client_get_status_code(client);
    }
    /* Only requests that can be repeated unchanged: a body is not sent twice. */
    bool is_refused = false;
    for (int hop = 0; err == ESP_OK && method == HOST_HTTP_GET && poll_transport_is_redirect(http_status) &&
                      hop < REDIRECTS_MAX;
         hop++) {
        redirect_t redirect = follow_redirect(request, client, app_name, only_listed_hosts);
        if (redirect == REDIRECT_NONE) {
            break;
        }
        if (redirect == REDIRECT_REFUSED) {
            is_refused = true;
            break;
        }
        /* The hops share one request's deadline: a chain of slow servers must not hold the
         * radio for four deadlines. */
        int64_t left_ms = REQUEST_WITH_REDIRECTS_MS - (poller_session_now_ms() - started_ms);
        if (left_ms <= 0) {
            err = ESP_ERR_TIMEOUT;
            break;
        }
        if (left_ms < REQUEST_TIMEOUT_MS) {
            esp_http_client_set_timeout_ms(client, (int)left_ms);
        }
        err = esp_http_client_open(client, 0);
        http_status = 0;
        if (err == ESP_OK) {
            watch_socket(client);
            err = headers_or_why_not(client, request);
            http_status = esp_http_client_get_status_code(client);
        }
    }
    if (is_refused) {
        ESP_LOGW(SESSION_TAG, "%s/%d: redirected to a host its manifest does not list", app_name, number);
        poller_deliver_failure(app_name, number, wants_values, HOST_FAILED_NOT_ALLOWED);
    } else if (err != ESP_OK || http_status <= 0) {
        int why = failure_reason(client, err);
        request->network_failed = why == HOST_FAILED_NO_NETWORK || why == HOST_FAILED_NO_ANSWER ||
                                  why == HOST_FAILED_TIMEOUT;
        /* A poll over a list has one number for all items; the log names the failed item. */
        ESP_LOGW(SESSION_TAG, "%s/%d%s%s: no answer (%d): %s", app_name, number,
                 request->item[0] != '\0' ? " " : "", request->item, why, esp_err_to_name(err));
        poller_deliver_failure(app_name, number, wants_values, why);
    } else {
        request->response.status = http_status;
        int retry_after = answer_poll_cooldown(&request->response);
        if (!only_listed_hosts && retry_after > 0) {
            poller_deliver_retry_after(retry_after);
        }
        int64_t content_length = esp_http_client_get_content_length(client);
        request->response.length = esp_http_client_is_chunked_response(client) || content_length < 0 ||
                                           content_length > INT32_MAX
                                       ? -1
                                       : (int32_t)content_length;
        if (method == HOST_HTTP_HEAD) {
            request->headers.head_response = true;
            /* The headers are the answer. */
            if (wants_values) {
                for (int i = 0; i < request->poll.pick_count; i++) {
                    request->paths[i] = request->poll.pick[i];
                }
                json_pick_init(&request->pick, request->paths, request->poll.pick_count);
                poller_deliver_values(app_name, number, http_status, &request->response, &request->headers,
                                      &request->pick);
            } else {
                poller_deliver_piece(app_name, number, http_status, &request->response, &request->headers,
                                     request->piece, 0, HOST_DATA_FIRST | HOST_DATA_LAST);
            }
        } else if (wants_values) {
            poller_deliver_fetch_values(request, client, app_name, number, http_status);
        } else {
            poller_deliver_fetch_pieces(request, client, app_name, number, http_status);
        }
        bool is_ok = http_status >= HTTP_OK_FIRST && http_status <= HTTP_OK_LAST;
        ESP_LOG_LEVEL(is_ok ? ESP_LOG_INFO : ESP_LOG_WARN, SESSION_TAG, "%s/%d: HTTP %d in %d ms", app_name,
                      number, http_status, (int)(poller_session_now_ms() - started_ms));
    }
    stop_watchdog();
    esp_http_client_cleanup(client);
}

#define FETCH_HEADER_BYTES 4096
bool poller_session_fetch(const char *url, size_t max_bytes, poller_net_take_fn take, void *context,
                          int *http_status)
{
    *http_status = 0;
    static uint8_t           piece[HOST_DATA_CHUNK_MAX]; /* only this task fetches */
    esp_http_client_config_t config = {
        .url = url,
        .timeout_ms = REQUEST_TIMEOUT_MS,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .user_agent = USER_AGENT,
        /* A release file sits behind a redirect to an address over a kilobyte long; a
         * header has to fit in one piece. */
        .buffer_size = FETCH_HEADER_BYTES,
        /* The request for that address has to fit here. */
        .buffer_size_tx = FETCH_HEADER_BYTES,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        return false;
    }
    poller_session_abort_at(poller_session_now_ms() + REQUEST_WITH_REDIRECTS_MS);
    for (int hop = 0; hop <= REDIRECTS_MAX; hop++) {
        if (esp_http_client_open(client, 0) != ESP_OK) {
            break;
        }
        watch_socket(client);
        esp_http_client_fetch_headers(client);
        *http_status = esp_http_client_get_status_code(client);
        if (!poll_transport_is_redirect(*http_status)) {
            break;
        }
        poller_session_unwatch(); /* a redirect to another host closes the connection */
        if (esp_http_client_set_redirection(client) != ESP_OK) {
            break; /* a redirect is no file: nothing more is read */
        }
        discard_answer(client);
    }
    bool   is_ok = *http_status >= HTTP_OK_FIRST && *http_status <= HTTP_OK_LAST;
    size_t total = 0;
    int    length = 0;
    poller_session_abort_at(poller_session_now_ms() + FIRMWARE_WITHIN_MS);
    while (is_ok && (length = poller_session_read_piece(client, piece)) > 0) {
        total += (size_t)length;
        if (total > max_bytes || !take(context, piece, (size_t)length)) {
            is_ok = false;
        }
    }
    if (is_ok && length < 0) {
        *http_status = length == READ_TOO_LONG ? HOST_FAILED_TIMEOUT : HOST_FAILED_NO_ANSWER;
    }
    stop_watchdog();
    esp_http_client_cleanup(client);
    return is_ok && length == 0;
}
