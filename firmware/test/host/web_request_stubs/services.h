/* SPDX-License-Identifier: MIT */
#pragma once
#include "certificate.h"
static bool              certificate_present, file_read_fails, file_size_fails, distinct_certificates;
static bool              certificate_parse_fails, certificate_subject_fails;
static mbedtls_x509_crt *certificate_owned;

/* No scheduler or sockets: a request owns its response, events own mutations,
 * a package writer owns removal, and allocations remain owned until freed.
 * Failing operations do not manufacture successful output or modify their store. */
/* Package fixture: the empty wasm module 00 61 73 6d 01 00 00 00 and the JSON
 * {"name":"gamma","title":"Gamma","version":"1.2.3","abi":3}.
 * These lengths and SHA-256 values describe real bytes, not placeholder hashes. */
#define MODULE_HASH "93a44bbb96c751218e4c00d479e4c14358122a389acca16205b1e4d0dc5f9476"
#define HASH_TEXT   "30ad77d79b601218cf50cea5e7aa56ae80d972139f2639d0e07e61aabc834f8e"
#define INSTALL_BODY                                                                                         \
    "{\"version\":\"1.2.3\",\"files\":[{\"name\":\"app.wasm\",\"size\":8,\"sha256\":\"" MODULE_HASH          \
    "\"},{\"name\":\"manifest.json\",\"size\":58,\"sha256\":\"" HASH_TEXT "\"}]}"
static const char *package_manifest;
#define PACKAGE_MANIFEST "{\"name\":\"gamma\",\"title\":\"Gamma\",\"version\":\"1.2.3\",\"abi\":3}"
#define CERTIFICATE_MANIFEST                                                                                 \
    "{\"name\":\"gamma\",\"title\":\"Gamma\",\"version\":\"1.2.3\",\"abi\":3,\"certificates\":[\"root."      \
    "der\",\"second.der\"]}"
#define CERTIFICATE_MANIFEST_HASH "61e76e2ee3edf07584bb5ffd642c129b2d1a4d5d7cbaadc51ae31c56700b13ce"
#define CERTIFICATE_HASH          "12cc65259db87431ab254217b2231f15a885a4157f09dc8dbb4a4677c245e7e5"
#define SECOND_CERTIFICATE_HASH   "0ada616ca633c32e91d4278bd431ff0ce7bcb730f260adc48169b28718951271"
/* OpenAPI App and AppSetting: valid manifests with every returned fact. */
static const char *const manifests[] = {
    "{\"name\":\"alpha\",\"title\":\"Alpha\",\"version\":\"1.0.0\",\"abi\":3,\"hosts\":[\"example.org\""
    "],\"polls\":[{\"url\":\"https://example.org/feed\",\"every\":60}],\"intents\":[\"network_up"
    "\"],\"system\":false,\"writes_files\":true,\"fullscreen\":true,\"companion\":\"https://exa"
    "mple.org/control\",\"description\":\"Fixture description\",\"icon\":[\"###########\",\"#.."
    ".......#\",\"#.........#\",\"#.........#\",\"#.........#\",\"#.........#\",\"#.........#\","
    "\"#.........#\",\"#.........#\",\"#.........#\",\"###########\"],\"settings\":[{\"key\":\"lab"
    "el\",\"title\":\"Label\",\"type\":\"text\",\"default\":\"default\",\"help\":\"Label help\"},{\"key"
    "\":\"token\",\"title\":\"Token\",\"type\":\"secret\"},{\"key\":\"server\",\"title\":\"Server\",\"typ"
    "e\":\"url\"},{\"key\":\"hidden\",\"title\":\"Hidden\",\"type\":\"toggle\",\"hidden\":true},{\"key\""
    ":\"style\",\"title\":\"Style\",\"help\":\"Style help\",\"type\":\"choice\",\"options\":[\"plain\","
    "\"bold\"],\"default\":\"plain\"}]}",
    "{\"name\":\"beta\",\"title\":\"Beta\",\"version\":\"2.0.0\",\"abi\":3,\"hosts\":[\"example.org\"],"
    "\"polls\":[{\"url\":\"https://example.org/feed\",\"every\":60}],\"intents\":[\"network_up\"]"
    ",\"system\":false,\"writes_files\":true,\"fullscreen\":true,\"companion\":\"https://examp"
    "le.org/control\",\"description\":\"Fixture description\",\"icon\":[\"###########\",\"#...."
    ".....#\",\"#.........#\",\"#.........#\",\"#.........#\",\"#.........#\",\"#.........#\",\"#"
    ".........#\",\"#.........#\",\"#.........#\",\"###########\"],\"settings\":[{\"key\":\"label"
    "\",\"title\":\"Label\",\"type\":\"text\",\"default\":\"default\",\"help\":\"Label help\"},{\"key\":"
    "\"token\",\"title\":\"Token\",\"type\":\"secret\"},{\"key\":\"server\",\"title\":\"Server\",\"type\""
    ":\"url\"},{\"key\":\"hidden\",\"title\":\"Hidden\",\"type\":\"toggle\",\"hidden\":true},{\"key\":\""
    "style\",\"title\":\"Style\",\"help\":\"Style help\",\"type\":\"choice\",\"options\":[\"plain\",\"b"
    "old\"],\"default\":\"plain\"}]}",
};
static app_manifest_t installed[LAUNCHER_INSTALLED_MAX];
static int            installed_count;
static bool           files_present[2], closed[2], delivered[2], hurried[2];
static bool           device_covered[WEB_ROUTE_COUNT(WEB_DEVICE_ROUTES)],
    apps_covered[WEB_ROUTE_COUNT(WEB_APPS_ROUTES)];
static appconf_t   baseline;
static int         baseline_writes;
static int         stop_requested;
static bool        on_host, writer_held, confirmation_granted, confirmed_before_change, stop_after_response;
static unsigned    radio_holds;
static char        question_first[64], question_second[128], question_action[64];
static int64_t     clock_seconds, monotonic_us;
static int         question_icon;
static bool        async_started, async_completed, on_worker, async_fails, task_fails;
static httpd_req_t async_request;
static void (*worker_action)(void *);
static void         *worker_argument;
static esp_err_t     completed_result;
static const char   *request_host, *request_origin;
static uint32_t      admission_free, admission_block;
static unsigned      admission_refusals;
static int           send_fail_after;
static unsigned      sent_pieces;
static host_answer_t confirmation_answer;
static bool          event_fails, writer_fails, remove_fails, clock_fails, manifest_fails, translation_fails;
static bool glyph_fails, delivery_fails, receive_fails, send_fails, query_fails, fetch_fails, fetch_cut;
static const char        *manifest_failure_name;
static const char        *install_problem;
static bool               system_package;
static int                fetch_status;
static wifi_scan_result_t scan_result;
static int                secured_network;
static wifi_status_t      wifi_state;
static bool               time_known, has_panic, signal_known, partition_known;
static bool               probation, storage_mounted, area_available, usb_connected;
static const char        *failed_read_key;
static bool               fail_read_data, read_fault_reached;
static unsigned           allocations_live;
static void              *allocations[64];
static int                alloc_fail_after;
static bool               allocation_failed;
static char               installed_source[CATALOG_SOURCE_URL_MAX + 1], installed_name[APP_NAME_MAX + 1];
static char               installed_version[APP_VERSION_MAX + 1], installed_files[2049];
static int                installed_source_index, installed_authorities;
static char               fetched_url[CATALOG_URL_MAX + 1];
static uint8_t            stored_pack[GLYPHS_PACK_MAX_BYTES];
static size_t             stored_pack_size;
static glyphs_pack_t      extra_pack;
static const char        *translation_text;
static const char        *manifest_override[2], *translation_override[2];
static const uint8_t      default_catalog[] =
    "{\"catalog_version\":29,\"apps\":[{\"name\":\"gamma\",\"title\":\"Gamma catalog title\","
    "\"version\":\"1.2.3\",\"description\":\"Catalog fixture description\","
    "\"author\":\"Catalog fixture author\",\"abi\":3,\"firmware\":\"0.2.1\"}]}";
static const uint8_t *catalog_payload;
static size_t         catalog_length, catalog_piece;
static unsigned       redraws, partial_redraws, send_calls;
static uint32_t       log_end;
static char           log_text[LOG_CAPTURE_BYTES + 1];

typedef struct {
    char                status[48], type[48], body[512 * 1024 + 2], log_end[16], log_boot[16];
    size_t              size;
    bool                complete, started;
    http_fake_headers_t headers;
} response_t;
static response_t     response;
static httpd_req_t    active_request;
static bool           request_active;
static const uint8_t *input;
static size_t         input_size, input_at;
static const char    *input_query;

static void *request_malloc(size_t size)
{
    if (alloc_fail_after == 0) {
        allocation_failed = true;
        return NULL;
    }
    if (alloc_fail_after > 0) {
        alloc_fail_after--;
    }
    void *result = malloc(size);
    if (result != NULL) {
        size_t slot = 0;
        while (slot < sizeof allocations / sizeof allocations[0] && allocations[slot] != NULL) {
            slot++;
        }
        assert(slot < sizeof allocations / sizeof allocations[0]);
        allocations[slot] = result;
        allocations_live++;
    }
    return result;
}
static void *request_calloc(size_t count, size_t size)
{
    if (size != 0 && count > SIZE_MAX / size) {
        return NULL;
    }
    void *result = request_malloc(count * size);
    if (result != NULL) {
        memset(result, 0, count * size);
    }
    return result;
}
static void request_free(void *pointer)
{
    if (pointer == NULL) {
        return;
    }
    for (size_t i = 0; i < sizeof allocations / sizeof allocations[0]; i++) {
        if (allocations[i] == pointer) {
            allocations[i] = NULL;
            allocations_live--;
            break;
        }
    }
    free(pointer);
}
static bool valid_request(httpd_req_t *req)
{
    return request_active && req->handle == &response &&
           ((req == &active_request && !async_started) ||
            (req == &async_request && async_started && !async_completed));
}
esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *status)
{
    if (!valid_request(req) || status == NULL || strlen(status) >= sizeof response.status ||
        response.started) {
        return ESP_ERR_INVALID_ARG;
    }
    strcpy(response.status, status);
    return ESP_OK;
}
esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *type)
{
    if (!valid_request(req) || type == NULL || strlen(type) >= sizeof response.type || response.started) {
        return ESP_ERR_INVALID_ARG;
    }
    strcpy(response.type, type);
    return ESP_OK;
}
esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *key, const char *value)
{
    if (!valid_request(req) || key == NULL || value == NULL || response.started) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t added = http_fake_add_header(&response.headers, key, value);
    if (added != ESP_OK) {
        return added;
    }
    if (strlen(value) >= sizeof response.log_end) {
        return ESP_FAIL;
    }
    if (strcmp(key, "X-Log-End") == 0) {
        strcpy(response.log_end, value);
    } else if (strcmp(key, "X-Log-Boot") == 0) {
        strcpy(response.log_boot, value);
    }
    return ESP_OK;
}
static esp_err_t send_bytes(httpd_req_t *req, const char *bytes, ssize_t length, bool complete)
{
    if (!valid_request(req) || response.complete || length < 0 || (length > 0 && bytes == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }
    send_calls++;
    if (send_fails || send_fail_after == 0) {
        return ESP_FAIL;
    }
    if (send_fail_after > 0) {
        send_fail_after--;
    }
    if (length > 0) {
        sent_pieces++;
    }
    if ((size_t)length >= sizeof response.body - response.size) {
        return ESP_ERR_NO_MEM;
    }
    if (length > 0) {
        memcpy(response.body + response.size, bytes, (size_t)length);
    }
    response.size += (size_t)length;
    response.body[response.size] = '\0';
    response.started = true;
    response.complete = complete;
    return ESP_OK;
}
esp_err_t httpd_resp_send(httpd_req_t *req, const char *bytes, ssize_t size)
{
    return send_bytes(req, bytes, size, true);
}
esp_err_t httpd_resp_sendstr(httpd_req_t *req, const char *text)
{
    return text != NULL ? httpd_resp_send(req, text, (ssize_t)strlen(text)) : ESP_ERR_INVALID_ARG;
}
esp_err_t httpd_resp_send_chunk(httpd_req_t *req, const char *bytes, ssize_t size)
{
    return send_bytes(req, bytes, size, size == 0);
}
esp_err_t httpd_resp_sendstr_chunk(httpd_req_t *req, const char *text)
{
    return text != NULL ? httpd_resp_send_chunk(req, text, (ssize_t)strlen(text)) : ESP_ERR_INVALID_ARG;
}
esp_err_t httpd_resp_send_500(httpd_req_t *req)
{
    httpd_resp_set_status(req, "500 Internal Server Error");
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_sendstr(req, "Internal Server Error");
}
int httpd_req_recv(httpd_req_t *req, char *buffer, size_t length)
{
    if (!valid_request(req) || buffer == NULL || length == 0) {
        return -1;
    }
    if (receive_fails) {
        return -1;
    }
    size_t left = input_size - input_at;
    size_t count = length < left ? length : left;
    if (count > 17) {
        count = 17; /* legal short reads, unrelated to a firmware limit */
    }
    if (count > 0) {
        memcpy(buffer, input + input_at, count);
    }
    input_at += count;
    return (int)count;
}
esp_err_t httpd_req_get_url_query_str(httpd_req_t *req, char *buffer, size_t capacity)
{
    if (!valid_request(req) || buffer == NULL || capacity == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (query_fails) {
        return ESP_FAIL;
    }
    if (input_query == NULL || *input_query == '\0') {
        return ESP_ERR_NOT_FOUND;
    }
    size_t size = strlen(input_query);
    if (size >= capacity) {
        return ESP_FAIL;
    }
    memcpy(buffer, input_query, size + 1);
    return ESP_OK;
}
esp_err_t httpd_query_key_value(const char *query, const char *key, char *buffer, size_t capacity)
{
    if (query == NULL || key == NULL || buffer == NULL || capacity == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t key_size = strlen(key);
    for (const char *at = query; *at != '\0';) {
        size_t size = strcspn(at, "&");
        if (size > key_size && strncmp(at, key, key_size) == 0 && at[key_size] == '=') {
            size_t length = size - key_size - 1;
            if (length >= capacity) {
                return ESP_FAIL;
            }
            memcpy(buffer, at + key_size + 1, length);
            buffer[length] = '\0';
            return ESP_OK;
        }
        at += size;
        if (*at == '&') {
            at++;
        }
    }
    return ESP_ERR_NOT_FOUND;
}

bool events_call(events_call_fn action, void *argument)
{
    assert(action != NULL && !on_host);
    if (event_fails) {
        return false;
    }
    on_host = true;
    action(argument);
    on_host = false;
    return true;
}
static void settings_watched(const appconf_t *before, const appconf_t *now)
{
    assert(on_host);
    if (strcmp(before->wifi_ssid, now->wifi_ssid) != 0) {
        confirmed_before_change = confirmation_granted;
    }
}
host_answer_t host_confirm_on_device(const char *first, const char *second, int icon, const char *action)
{
    assert(!on_host && first != NULL && second != NULL && action != NULL && icon >= 0);
    snprintf(question_first, sizeof question_first, "%s", first);
    snprintf(question_second, sizeof question_second, "%s", second);
    snprintf(question_action, sizeof question_action, "%s", action);
    question_icon = icon;
    confirmation_granted = confirmation_answer == HOST_ANSWER_CONFIRMED;
    return confirmation_answer;
}
void host_stop_soon(host_stop_t why)
{
    assert(why == HOST_STOP_RESTART || why == HOST_STOP_FACTORY_RESET);
    stop_requested = why;
    stop_after_response = response.complete;
    if (why == HOST_STOP_FACTORY_RESET) {
        confirmed_before_change = confirmation_granted;
    }
    /* host.h: the response is sent first; OpenAPI: factory reset needs consent. */
    CHECK(stop_after_response || send_fails);
    CHECK(why != HOST_STOP_FACTORY_RESET || confirmation_granted);
}
int32_t app_system_time_set(int64_t seconds)
{
    assert(on_host);
    appconf_t current;
    settings_read(&current);
    if (clock_fails || current.time_auto || seconds < HOST_CLOCK_MIN || seconds > HOST_CLOCK_MAX) {
        return HOST_ERR_FAILED;
    }
    clock_seconds = seconds;
    return HOST_OK;
}
static int app_index(const char *name)
{
    if (name == NULL) {
        return -1;
    }
    for (int i = 0; i < 2; i++) {
        if (strcmp(name, i == 0 ? "alpha" : "beta") == 0) {
            return i;
        }
    }
    return -1;
}
const app_manifest_t *launcher_installed(int *count)
{
    assert(on_host && count != NULL);
    *count = installed_count;
    return installed;
}
int launcher_read_installed(app_manifest_t *copy, int capacity)
{
    assert(copy != NULL && capacity >= LAUNCHER_INSTALLED_MAX && !on_host);
    memcpy(copy, installed, (size_t)installed_count * sizeof *copy);
    return installed_count;
}
static int store_stat(const char *path, struct stat *info)
{
    assert(path != NULL && info != NULL);
    if (strcmp(path, STORAGE_APPS_ROOT) == 0 ||
        (strcmp(path, STORAGE_APPS_ROOT "/alpha") == 0 && files_present[0]) ||
        (strcmp(path, STORAGE_APPS_ROOT "/beta") == 0 && files_present[1])) {
        memset(info, 0, sizeof *info);
        info->st_mode = S_IFDIR;
        return 0;
    }
    errno = ENOENT;
    return -1;
}
char *app_store_read_manifest(const char *root, const char *name)
{
    int i = app_index(name);
    if (root == NULL || strcmp(root, STORAGE_APPS_ROOT) != 0 || i < 0 || !files_present[i] ||
        manifest_fails || (manifest_failure_name != NULL && strcmp(name, manifest_failure_name) == 0)) {
        return NULL;
    }
    if (!certificate_present) {
        return strdup(manifest_override[i] != NULL ? manifest_override[i] : manifests[i]);
    }
    size_t     length = strlen(manifests[i]);
    const char suffix[] = ",\"certificates\":[\"root.der\"]}";
    char      *text = malloc(length + sizeof suffix);
    if (text != NULL) {
        memcpy(text, manifests[i], length - 1);
        strcpy(text + length - 1, suffix);
    }
    return text;
}
char *app_store_read_translation(const char *root, const char *name, const char *language)
{
    int i = app_index(name);
    if (root == NULL || strcmp(root, STORAGE_APPS_ROOT) != 0 || i < 0 || !files_present[i] ||
        language == NULL || strcmp(language, "ru") != 0 || translation_fails ||
        (translation_text == NULL && translation_override[i] == NULL)) {
        return NULL;
    }
    return strdup(translation_override[i] != NULL ? translation_override[i] : translation_text);
}
bool app_store_is_file_name(const char *file)
{
    if (file == NULL || *file == '\0' || *file == '.' || strlen(file) > APP_FILE_NAME_MAX) {
        return false;
    }
    size_t length = strlen(file);
    /* app_store.h: upload staging names are reserved, never package files. */
    return strspn(file, "abcdefghijklmnopqrstuvwxyz0123456789.-_") == length &&
           (length < 4 || strcmp(file + length - 4, ".new") != 0);
}
long app_store_file_size(const char *root, const char *name, const char *file)
{
    if (root == NULL || strcmp(root, STORAGE_APPS_ROOT) != 0 || app_index(name) < 0 ||
        !app_store_is_file_name(file)) {
        return APP_FILE_FAILED;
    }
    if (file_size_fails) {
        return APP_FILE_FAILED;
    }
    if (strcmp(file, "root.der") == 0 && certificate_present) {
        return distinct_certificates && app_index(name) == 0 ? sizeof second_certificate
                                                             : sizeof root_certificate;
    }
    const char *translation = translation_override[app_index(name)] != NULL
                                  ? translation_override[app_index(name)]
                                  : translation_text;
    return strcmp(file, "manifest.ru") == 0 && translation != NULL ? (long)strlen(translation)
                                                                   : APP_FILE_NOT_FOUND;
}
long app_store_read_file(const char *root, const char *name, const char *file, long offset, void *bytes,
                         size_t capacity)
{
    if (bytes == NULL || offset < 0 || capacity == 0 || file_read_fails) {
        return APP_FILE_FAILED;
    }
    long size = app_store_file_size(root, name, file);
    if (size < 0) {
        return size;
    }
    if (offset >= size) {
        return 0;
    }
    if (strcmp(file, "root.der") != 0) {
        return APP_FILE_FAILED;
    }
    size_t length = (size_t)(size - offset);
    if (length > capacity) {
        length = capacity;
    }
    const unsigned char *certificate = distinct_certificates && app_index(name) == 0 ? second_certificate
                                                                                     : root_certificate;
    memcpy(bytes, certificate + offset, length);
    return (long)length;
}
void mbedtls_x509_crt_init(mbedtls_x509_crt *certificate)
{
    assert(certificate != NULL && certificate_owned == NULL);
    memset(certificate, 0, sizeof *certificate);
    certificate_owned = certificate;
}
void mbedtls_x509_crt_free(mbedtls_x509_crt *certificate)
{
    assert(certificate != NULL && certificate_owned == certificate);
    memset(certificate, 0, sizeof *certificate);
    certificate_owned = NULL;
}
int mbedtls_x509_crt_parse_der(mbedtls_x509_crt *certificate, const unsigned char *data, size_t size)
{
    if (certificate == NULL || certificate_owned != certificate || data == NULL || certificate_parse_fails) {
        return -1;
    }
    if (size == sizeof root_certificate && memcmp(data, root_certificate, size) == 0) {
        certificate->subject = 1;
    } else if (size == sizeof second_certificate && memcmp(data, second_certificate, size) == 0) {
        certificate->subject = 2;
    } else {
        return -1;
    }
    certificate->ca_istrue = 1;
    return 0;
}
int mbedtls_x509_dn_gets(char *text, size_t size, const int *subject)
{
    const char *name = certificate_owned != NULL && certificate_owned->subject == 2
                           ? "CN=Distinct request fixture CA, O=Fixture organization"
                           : "CN=NumericString regression CA";
    if (text == NULL || size <= strlen(name) || certificate_owned == NULL ||
        subject != &certificate_owned->subject || (*subject != 1 && *subject != 2) ||
        certificate_subject_fails) {
        return -1;
    }
    strcpy(text, name);
    return (int)strlen(text);
}

bool app_install_begin(const char *name)
{
    if (name != NULL && !app_manifest_is_valid_name(name)) {
        return false;
    }
    if (writer_held || writer_fails) {
        return false;
    }
    writer_held = true;
    return true;
}
void app_install_end(void)
{
    assert(writer_held);
    writer_held = false;
}
void host_close_app(const char *name)
{
    assert(on_host);
    int i = app_index(name);
    assert(i >= 0);
    /* host.h: termination sees the manifest before file removal. */
    CHECK(files_present[i]);
    closed[i] = true;
}
bool launcher_remove(const char *name, bool forgets)
{
    assert(on_host && writer_held);
    int i = app_index(name);
    if (i < 0 || !files_present[i] || remove_fails) {
        return false;
    }
    /* host.h host_close_app: close before deleting files. */
    CHECK(closed[i]);
    files_present[i] = false;
    if (forgets) {
        app_kv_erase(name);
    }
    return true;
}
/* The order the page asked for; the test decides what the store makes of it. */
static launcher_order_result_t order_store_result = LAUNCHER_ORDER_KEPT;
static char                    ordered_names[LAUNCHER_INSTALLED_MAX][APP_NAME_MAX + 1];
static int                     ordered_count;
static bool                    order_moving;
launcher_order_result_t        launcher_reorder_apps(const char *const *names, int count)
{
    assert(on_host && count >= 0 && count <= LAUNCHER_INSTALLED_MAX);
    ordered_count = count;
    if (count != installed_count) {
        return LAUNCHER_ORDER_NOT_A_SET;
    }
    bool taken[LAUNCHER_INSTALLED_MAX] = { false };
    for (int k = 0; k < count; k++) {
        bool found = false;
        for (int j = 0; j < installed_count; j++) {
            if (!taken[j] && names[k] != NULL && strcmp(names[k], installed[j].name) == 0) {
                taken[j] = true;
                found = true;
                break;
            }
        }
        if (!found) {
            return LAUNCHER_ORDER_NOT_A_SET;
        }
    }
    for (int k = 0; k < count; k++) {
        snprintf(ordered_names[k], sizeof ordered_names[k], "%s", names[k]);
    }
    return order_store_result;
}
launcher_order_result_t host_set_menu_order(const char *const *names, int count)
{
    assert(on_host);
    if (order_moving) {
        return LAUNCHER_ORDER_MOVING;
    }
    return launcher_reorder_apps(names, count);
}
void host_reload_apps(void)
{
    assert(on_host);
    installed_count = 0;
    for (int i = 0; i < 2; i++) {
        if (files_present[i]) {
            assert(app_manifest_parse(manifests[i], &installed[installed_count]) == APP_MANIFEST_OK);
            installed_count++;
        }
    }
}
bool host_deliver(const char *name, const app_delivery_t *delivery)
{
    assert(on_host && delivery != NULL);
    int i = app_index(name);
    if (i < 0 || !files_present[i] || delivery_fails) {
        return false;
    }
    /* OpenAPI /api/apps/settings: the recipient receives app_on_settings. */
    CHECK(delivery->kind == APP_DELIVERY_SETTINGS);
    delivered[i] = true;
    return true;
}
void poller_hurry(const char *name)
{
    assert(on_host);
    int i = app_index(name);
    assert(i >= 0 && files_present[i]);
    hurried[i] = true;
}
bool app_install_files_are_valid(const json_t *files)
{
    /* app_install.h and app_install.c: this boundary checks list shape and
     * block quotas. Filename/hash/download checks belong to the installer. */
    int count = json_is_array(files) ? json_count(files) : 0;
    if (count < 2 || count > CATALOG_APP_FILES_MAX) {
        return false;
    }
    long data_bytes = 0;
    for (int i = 0; i < count; i++) {
        const json_t *file = json_at(files, i), *name = json_get(file, "name");
        const json_t *size = json_get(file, "size");
        if (!json_is_string(name) || !json_is_number(size) || size->number < 0) {
            return false;
        }
        if ((i == 0 && (strcmp(name->text, "app.wasm") != 0 || size->number > APP_MODULE_MAX_BYTES)) ||
            (i == count - 1 && (strcmp(name->text, "manifest.json") != 0 || size->number > 8192))) {
            return false;
        }
        if (i > 0 && i < count - 1) {
            if (size->number > APP_FILES_MAX_BYTES) {
                return false;
            }
            data_bytes += ((long)size->number + MANIFEST_FILE_BLOCK_BYTES - 1) / MANIFEST_FILE_BLOCK_BYTES *
                          MANIFEST_FILE_BLOCK_BYTES;
            if (data_bytes > APP_FILES_MAX_BYTES) {
                return false;
            }
        }
        for (int j = 0; j < i; j++) {
            if (strcmp(json_get(json_at(files, j), "name")->text, name->text) == 0) {
                return false;
            }
        }
    }
    return true;
}
const char *app_install_run(const char *source, int index, const char *name, const json_t *files,
                            const app_install_options_t *options)
{
    assert(!on_host);
    if (source == NULL || !catalog_sources_are_valid(source) || index < 0 || index > 3 ||
        !app_manifest_is_valid_name(name) || !app_install_files_are_valid(files) || options == NULL ||
        options->approved_authorities < 0 || options->approved_authorities > 2) {
        return "Invalid catalog entry.";
    }
    /* app_install.h and OpenAPI source parameter: index must still identify
     * the selected URL when installation begins (app_install.c source_matches). */
    char current_sources[CATALOG_SOURCES_TEXT_MAX], current_source[CATALOG_SOURCE_URL_MAX + 1];
    settings_load_sources(current_sources, sizeof current_sources);
    if (!catalog_source_at(current_sources, index, current_source, sizeof current_source) ||
        strcmp(source, current_source) != 0) {
        return "Source changed.";
    }
    const json_t *file;
    json_for_each(file, files)
    {
        const json_t *filename = json_get(file, "name"), *size = json_get(file, "size");
        const json_t *hash = json_get(file, "sha256");
        if (!app_store_is_file_name(filename->text) || size->number < 1 || !json_is_string(hash) ||
            strlen(hash->text) != 64 || strspn(hash->text, "0123456789abcdefABCDEF") != 64) {
            return "Invalid catalog entry.";
        }
    }
    app_manifest_t manifest;
    if (app_manifest_parse(package_manifest, &manifest) != APP_MANIFEST_OK ||
        (options->version != NULL && strcmp(options->version, manifest.version) != 0)) {
        return "Invalid manifest.";
    }
    char certificates[MANIFEST_CERTIFICATES_MAX][MANIFEST_FILE_NAME_MAX + 1];
    int  count = app_manifest_certificates(package_manifest, certificates, MANIFEST_CERTIFICATES_MAX);
    if (count < 0 || count != options->approved_authorities) {
        return "Not confirmed.";
    }
    for (int i = 0; i < count; i++) {
        bool supplied = false;
        json_for_each(file, files)
        {
            if (strcmp(json_get(file, "name")->text, certificates[i]) == 0) {
                supplied = true;
                size_t      expected_size = i == 0 ? sizeof root_certificate : sizeof second_certificate;
                const char *expected_hash = i == 0 ? CERTIFICATE_HASH : SECOND_CERTIFICATE_HASH;
                if (json_get(file, "size")->number != (int64_t)expected_size ||
                    strcmp(json_get(file, "sha256")->text, expected_hash) != 0) {
                    return "Checksum mismatch.";
                }
            }
        }
        if (!supplied) {
            return "Invalid manifest.";
        }
    }
    if (system_package) {
        assert(options->confirm_system != NULL);
        const char *problem = options->confirm_system();
        if (problem != NULL) {
            return problem;
        }
    }
    if (install_problem != NULL) {
        return install_problem;
    }
    strcpy(installed_source, source);
    strcpy(installed_name, name);
    snprintf(installed_version, sizeof installed_version, "%s",
             options->version != NULL ? options->version : "");
    installed_source_index = index;
    installed_authorities = options->approved_authorities;
    char *text = json_print(files);
    assert(text != NULL && strlen(text) < sizeof installed_files);
    strcpy(installed_files, text);
    free(text);
    return NULL;
}
bool poller_fetch(const char *url, size_t max_bytes, poller_take_fn take, void *context, int *status)
{
    assert(url != NULL && take != NULL && context != NULL && status != NULL && max_bytes > 0);
    snprintf(fetched_url, sizeof fetched_url, "%s", url);
    *status = fetch_status;
    if (fetch_fails) {
        return false;
    }
    /* poller.h / poller_session_fetch: arbitrary pieces, a cumulative byte
     * limit, and no delivery of a piece that would exceed that limit. */
    size_t offset = 0;
    while (offset < catalog_length) {
        size_t length = catalog_length - offset;
        if (length > catalog_piece) {
            length = catalog_piece;
        }
        if (length > max_bytes - offset || !take(context, catalog_payload + offset, length)) {
            return false;
        }
        offset += length;
        if (fetch_cut && offset >= 48) {
            return false;
        }
    }
    return true;
}
void power_hold_radio(void)
{
    radio_holds++;
}
void power_release_radio(void)
{
    assert(radio_holds > 0);
    radio_holds--;
}
wifi_scan_result_t wifi_scan_networks(wifi_network_t *records, uint16_t capacity, uint16_t *count)
{
    if (records == NULL || count == NULL || capacity == 0) {
        return WIFI_SCAN_FAILED;
    }
    if (radio_holds == 0) {
        return WIFI_SCAN_BUSY;
    }
    if (scan_result != WIFI_SCAN_OK) {
        return scan_result;
    }
    *count = capacity < WIFI_SCAN_NETWORKS_MAX ? capacity : WIFI_SCAN_NETWORKS_MAX;
    for (uint16_t i = 0; i < *count; i++) {
        snprintf(records[i].ssid, sizeof records[i].ssid, "Network-%02u", i);
        records[i].rssi = -30 - i;
        records[i].secured = secured_network < 0 ? i % 2 == 0 : i == secured_network;
    }
    return WIFI_SCAN_OK;
}
void wifi_get_status(wifi_status_t *status)
{
    assert(status != NULL);
    *status = wifi_state;
}
bool wifi_signal(int *rssi)
{
    assert(rssi != NULL);
    if (signal_known) {
        *rssi = -57;
    }
    return signal_known;
}
void host_redraw(bool full)
{
    assert(on_host);
    redraws++;
    if (!full) {
        partial_redraws++;
    }
}
bool glyphs_install(const uint8_t *pack, size_t size)
{
    assert(on_host && pack != NULL && (uintptr_t)pack % 4 == 0);
    if (glyph_fails || size > sizeof stored_pack || gfx_pack_bytes(pack, size) != size) {
        return false;
    }
    memcpy(stored_pack, pack, size);
    stored_pack_size = size;
    return true;
}
bool glyphs_remove(const char *name)
{
    assert(on_host && name != NULL);
    if (!glyph_fails && extra_pack.bytes > 0 && strcmp(name, extra_pack.name) == 0) {
        extra_pack.bytes = 0;
        return true;
    }
    if (glyph_fails || stored_pack_size == 0 || strcmp(name, gfx_pack_name(stored_pack)) != 0) {
        return false;
    }
    stored_pack_size = 0;
    return true;
}
int glyphs_list(glyphs_pack_t packs[GLYPHS_PACKS_MAX])
{
    assert(packs != NULL);
    int count = 0;
    if (stored_pack_size > 0) {
        strcpy(packs[count].name, gfx_pack_name(stored_pack));
        packs[count++].bytes = stored_pack_size;
    }
    if (extra_pack.bytes > 0) {
        packs[count++] = extra_pack;
    }
    return count;
}
size_t glyphs_free_bytes(void)
{
    return 65536 - ((stored_pack_size + 4095) / 4096) * 4096 - ((extra_pack.bytes + 4095) / 4096) * 4096;
}
uint32_t esp_get_free_heap_size(void)
{
    return admission_free;
}
uint32_t esp_get_minimum_free_heap_size(void)
{
    return 80000;
}
size_t heap_caps_get_largest_free_block(uint32_t caps)
{
    assert(caps == MALLOC_CAP_DEFAULT);
    return admission_block;
}
int64_t esp_timer_get_time(void)
{
    return monotonic_us;
}
int esp_reset_reason(void)
{
    return 4;
}
bool m3_area_available(void)
{
    return area_available;
}
size_t m3_area_most_used(void)
{
    return area_available ? 1234 : 0;
}
const esp_app_desc_t *esp_app_get_description(void)
{
    static const esp_app_desc_t desc = { .version = "0.2.1",
                                         .idf_ver = "v5.5.5",
                                         .date = "Nov 30 2026",
                                         .app_elf_sha256 = {
                                             0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b,
                                             0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16,
                                             0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20 } };
    return &desc;
}
const esp_partition_t *esp_ota_get_running_partition(void)
{
    static const esp_partition_t partition = { .label = "ota_0" };
    return partition_known ? &partition : NULL;
}
bool ota_is_on_probation(void)
{
    return probation;
}
uint32_t image_layout_partition_table(void)
{
    return 0x24a7;
}
bool net_time_is_known(void)
{
    return time_known;
}
int64_t net_time_now(void)
{
    return time_known ? clock_seconds : 0;
}
bool crash_note_text(char *text, size_t size)
{
    if (text == NULL || size < sizeof "fault fixture" || !has_panic) {
        return false;
    }
    strcpy(text, "fault fixture");
    return true;
}
bool usb_serial_jtag_is_connected(void)
{
    return usb_connected;
}
bool storage_is_mounted(void)
{
    return storage_mounted;
}
void storage_usage(size_t *used, size_t *total)
{
    assert(used != NULL && total != NULL);
    *used = storage_mounted ? 8192 : 0;
    *total = storage_mounted ? 655360 : 0;
}
void memory_read(memory_counts_t *counts)
{
    assert(counts != NULL);
    *counts = (memory_counts_t){ .refusals = 5 + admission_refusals, .failed_allocations = 17 };
}
uint32_t esp_random(void)
{
    return 0x12345;
}
size_t log_capture_read(char *text, size_t size, uint32_t *end)
{
    assert(text != NULL && size > 0);
    size_t length = strlen(log_text);
    if (length >= size) {
        length = size - 1;
    }
    memcpy(text, log_text + strlen(log_text) - length, length);
    text[length] = '\0';
    if (end != NULL) {
        *end = log_end;
    }
    return length;
}
static esp_err_t request_get_blob(nvs_handle_t handle, const char *key, void *value, size_t *length)
{
    if (failed_read_key != NULL && strcmp(key, failed_read_key) == 0 && (value != NULL) == fail_read_data) {
        read_fault_reached = true;
        return ESP_FAIL;
    }
    return nvs_get_blob(handle, key, value, length);
}
static void set_initial_setting(const char *key, const char *value)
{
    char problem[APPCONF_PROBLEM_MAX];
    on_host = true;
    assert(settings_set(key, strlen(key), value, problem, sizeof problem, NULL) == SETTINGS_CHANGED);
    on_host = false;
}
static void reset_case(void)
{
    assert(allocations_live == 0 && !on_host && !writer_held && radio_holds == 0);
    assert(worker_action == NULL && !atomic_load(&s_is_waiting));
    async_started = async_completed = on_worker = async_fails = task_fails = false;
    request_host = "192.168.4.1";
    request_origin = NULL;
    admission_free = 100000;
    admission_block = 64000;
    admission_refusals = 0;
    send_fail_after = -1;
    sent_pieces = send_calls = 0;
    redraws = partial_redraws = 0;
    catalog_payload = default_catalog;
    catalog_length = sizeof default_catalog - 1;
    catalog_piece = 41;
    question_icon = -1;
    nvs_fake_reset();
    /* Seed through NVS fixture helpers, not through the handlers under test. */
    nvs_handle_t handle;
    assert(nvs_open("cfg", NVS_READWRITE, &handle) == ESP_OK);
    assert(nvs_set_str(handle, "wssid", "Old") == ESP_OK);
    assert(nvs_set_str(handle, "wpass", "old-password") == ESP_OK);
    assert(nvs_set_str(handle, "name", "Fixture Desk") == ESP_OK);
    assert(nvs_set_str(handle, "ntp", "clock.fixture.example") == ESP_OK);
    assert(nvs_set_str(handle, "tz", "NPT-5:45") == ESP_OK);
    assert(nvs_set_str(handle, "tz_city", "Kathmandu") == ESP_OK);
    assert(nvs_set_str(handle, "default_app", "calendar") == ESP_OK);
    assert(nvs_set_u16(handle, "rf_data", 137) == ESP_OK);
    assert(nvs_set_u16(handle, "rf_button", 293) == ESP_OK);
    assert(nvs_set_u8(handle, "rf_full", 19) == ESP_OK);
    assert(nvs_set_u8(handle, "rf_keep", 43) == ESP_OK);
    assert(nvs_set_u8(handle, "menu_idle", 11) == ESP_OK);
    assert(nvs_set_u8(handle, "font", 1) == ESP_OK);
    assert(nvs_set_u8(handle, "log_level", 2) == ESP_OK);
    assert(nvs_set_u8(handle, "power_saving", 0) == ESP_OK);
    assert(nvs_set_u8(handle, "refresh_fast", 0) == ESP_OK);
    assert(nvs_set_u8(handle, "dither", 0) == ESP_OK);
    assert(nvs_set_u8(handle, "log_enabled", 0) == ESP_OK);
    assert(nvs_set_u8(handle, "header_clock", 1) == ESP_OK);
    assert(nvs_set_u8(handle, "app_auto_update", 1) == ESP_OK);
    assert(nvs_set_u8(handle, "time_auto", 0) == ESP_OK);
    nvs_close(handle);
    settings_start("a1b2");
    settings_read(&baseline);
    nvs_fake_put_blob("appkv", "a.alpha", "label", "alpha-old", 9);
    nvs_fake_put_blob("appkv", "a.beta", "label", "beta-old", 8);
    nvs_fake_put_blob("appkv", "a.beta", "token", "old-secret", 10);
    nvs_fake_put_blob("appkv", "a.beta", "server", "https://old.example", 19);
    assert(settings_save_menu_order("beta\nalpha\n") == ESP_OK);
    baseline_writes = nvs_fake_writes();
    memset(installed, 0, sizeof installed);
    manifest_override[0] = manifest_override[1] = NULL;
    translation_override[0] = translation_override[1] = NULL;
    installed_count = 2;
    for (int i = 0; i < 2; i++) {
        assert(app_manifest_parse(manifests[i], &installed[i]) == APP_MANIFEST_OK);
    }
    memset(files_present, 1, sizeof files_present);
    memset(closed, 0, sizeof closed);
    memset(delivered, 0, sizeof delivered);
    memset(hurried, 0, sizeof hurried);
    stop_requested = -1;
    confirmation_answer = HOST_ANSWER_CONFIRMED;
    confirmation_granted = confirmed_before_change = stop_after_response = false;
    clock_seconds = HOST_CLOCK_MIN;
    monotonic_us = 123456789;
    time_known = has_panic = signal_known = false;
    partition_known = storage_mounted = area_available = true;
    probation = false;
    usb_connected = true;
    question_first[0] = question_second[0] = question_action[0] = '\0';
    failed_read_key = NULL;
    fail_read_data = read_fault_reached = false;
    package_manifest = PACKAGE_MANIFEST;
    event_fails = writer_fails = remove_fails = clock_fails = manifest_fails = translation_fails = false;
    order_store_result = LAUNCHER_ORDER_KEPT;
    ordered_count = 0;
    order_moving = false;
    glyph_fails = delivery_fails = receive_fails = send_fails = query_fails = fetch_fails = fetch_cut = false;
    manifest_failure_name = install_problem = translation_text = NULL;
    system_package = false;
    certificate_present = file_read_fails = file_size_fails = distinct_certificates = false;
    certificate_parse_fails = certificate_subject_fails = false;
    assert(certificate_owned == NULL);
    fetch_status = 200;
    scan_result = WIFI_SCAN_OK;
    secured_network = -1;
    wifi_state = (wifi_status_t){ .phase = WIFI_PHASE_ONLINE, .ssid = "Bench", .address = "192.0.2.1" };
    json_fail_after = -1;
    json_allocation_failed = json_fault_active = false;
    json_allocations = 0;
    alloc_fail_after = -1;
    allocation_failed = false;
    memset(allocations, 0, sizeof allocations);
    installed_source[0] = installed_name[0] = installed_version[0] = installed_files[0] = fetched_url[0] =
        '\0';
    installed_source_index = installed_authorities = -1;
    stored_pack_size = 0;
    memset(&extra_pack, 0, sizeof extra_pack);
    memset(stored_pack, 0, sizeof stored_pack);
    strcpy(log_text, "old\nnew\n");
    log_end = 100;
}

/* ESP-IDF asynchronous request ownership and FreeRTOS task boundary. The test
 * pumps a deferred action after answer_route returns; no threads or sleeps. */
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *req, const char *key, char *text, size_t size)
{
    if (!valid_request(req) || text == NULL || size == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    const char *value = strcmp(key, "Host") == 0 ? request_host : request_origin;
    if (value == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    if (strlen(value) >= size) {
        return ESP_FAIL;
    }
    strcpy(text, value);
    return ESP_OK;
}
esp_err_t httpd_req_async_handler_begin(httpd_req_t *req, httpd_req_t **copy)
{
    assert(valid_request(req) && !async_started);
    if (async_fails) {
        return ESP_ERR_NO_MEM;
    }
    async_request = *req;
    *copy = &async_request;
    async_started = true;
    return ESP_OK;
}
esp_err_t httpd_req_async_handler_complete(httpd_req_t *req)
{
    assert(valid_request(req) && req == &async_request);
    async_completed = true;
    return ESP_OK;
}
void web_connections_complete(httpd_req_t *req, esp_err_t result)
{
    completed_result = result;
    CHECK(httpd_req_async_handler_complete(req) == ESP_OK);
}
void vTaskDelete(void *task)
{
    assert(on_worker && task == NULL);
}
int xTaskCreate(void (*action)(void *), const char *name, unsigned stack, void *argument, unsigned priority,
                TaskHandle_t *handle)
{
    assert(action != NULL && argument != NULL && name != NULL && stack > 0 && priority > 0);
    assert(handle == NULL && worker_action == NULL);
    if (task_fails) {
        return 0;
    }
    worker_action = action;
    worker_argument = argument;
    return pdPASS;
}
bool memory_has(memory_need_t need)
{
    /* specification.md Memory: page and session admission. All valid needs
     * remain usable when a route runs on the server instead of a worker. */
    static const uint32_t free_kib[] = { 60, 24, 32, 40 };
    static const uint32_t block_kib[] = { 17, 8, 8, 16 };
    if (need == MEMORY_FOR_A_GLYPH_PACK) {
        return memory_has_glyph_pack(GLYPHS_PACK_MAX_BYTES);
    }
    assert(need >= MEMORY_FOR_A_SESSION && need <= MEMORY_FOR_A_PICTURE);
    bool has = admission_free >= free_kib[need] * 1024 && admission_block >= block_kib[need] * 1024;
    admission_refusals += !has;
    return has;
}
bool memory_has_glyph_pack(size_t size)
{
    /* specification.md Memory: body plus compaction and spare heap. */
    bool has = size > 0 && size <= GLYPHS_PACK_MAX_BYTES && admission_free >= size + 32 * 1024 &&
               admission_block >= size + 16 * 1024;
    admission_refusals += !has;
    return has;
}
