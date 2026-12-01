/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * The runtime of one application: module check and load, contract calls linked into it,
 * handlers called on a budget, strings put in place. The calls are in app_api_<area>.c.
 */
#include <assert.h>
#include <stdio.h>

#include "app_internal.h"
#include "wasm_check.h"
#include "answer_headers.h"
#include "app_abi.h"
#include "m3_env.h"

/* Interpreter value stack, separate from the application's memory. */
#define INTERPRETER_STACK_BYTES 4096

/* Maximum run time of one handler. A full-screen draw takes an interpreted application tens
 * of milliseconds; a handler still running after this is stuck. */
#define HANDLER_BUDGET_MS 3000

#define YIELDS_PER_CLOCK_CHECK 1024

static const char STOPPED_TOO_LONG[] = "it ran too long";

static const struct {
    const char *name;
    uint32_t    arguments;
    bool        has_result;
} EXPORTS[EXPORT_COUNT] = {
#define APP_EXPORT_ROW(name, arguments, has_result) [EXPORT_##name] = { #name, arguments, has_result },
#include "host_exports.inc"
#undef APP_EXPORT_ROW
};

/* Fails the build when an export is added to the contract until the host calls it and the number is
 * updated. */
_Static_assert(EXPORT_COUNT == 18, "every export of host_api.h is called by the host");

/* The application whose handler is running, for m3_Yield(): the interpreter calls it without
 * naming the application. One application and one host task exist. */
static struct {
    const app_services_t *services;
    int64_t               deadline_ms;
    unsigned              yields;
} s_running;

/* Bulk memory work and host calls force a clock read; ordinary interpreter yields sample it. */
M3Result m3_YieldMemory(void)
{
    if (s_running.services == NULL) {
        return m3Err_none;
    }
    return s_running.services->uptime_ms() > s_running.deadline_ms ? STOPPED_TOO_LONG : m3Err_none;
}

M3Result m3_Yield(void)
{
    if (++s_running.yields % YIELDS_PER_CLOCK_CHECK != 0) {
        return m3Err_none;
    }
    return m3_YieldMemory();
}

static void start_budget(const app_services_t *services)
{
    s_running.services = services;
    s_running.yields = 0;
    s_running.deadline_ms = services->uptime_ms() + HANDLER_BUDGET_MS;
}

/* The device does nothing else while a handler runs. */
#define HANDLER_SLOW_MS 400

static int64_t stop_budget(M3Result *result)
{
    int64_t took_ms = s_running.services != NULL
                          ? s_running.services->uptime_ms() - (s_running.deadline_ms - HANDLER_BUDGET_MS)
                          : 0;
    if (*result == m3Err_none && took_ms > HANDLER_BUDGET_MS) {
        *result = STOPPED_TOO_LONG;
    }
    s_running.services = NULL;
    return took_ms;
}

/* wasm3 signatures: result, then arguments. v nothing, i i32, I i64, * pointer into the
 * application's memory. */
static const struct {
    const char *name;
    const char *signature;
    M3RawCall   function;
} HOST_API[] = {
#define HOST_IMPORT_ROW(name, signature) { #name, signature, app_api_##name },
#include "host_imports.inc" /* generated from sdk/host_api.h by tools/perinkpheral imports */
};
#define HOST_API_COUNT (sizeof HOST_API / sizeof HOST_API[0])

/* System API: linked when the manifest asked for it. */
static const struct {
    const char *name;
    const char *signature;
    M3RawCall   function;
} SYSTEM_API[] = {
#include "system_imports.inc" /* generated from sdk/host_api.h by tools/perinkpheral imports */
#undef HOST_IMPORT_ROW
};
#define SYSTEM_API_COUNT (sizeof SYSTEM_API / sizeof SYSTEM_API[0])

/* File writing: linked when the manifest says it writes. */
#define FILE_WRITE_CALL "file_write"

static bool is_offered(const uint8_t *module_name, uint32_t module_length, const uint8_t *field_name,
                       uint32_t field_length, unsigned grants)
{
    if (module_length != strlen(HOST_MODULE) || memcmp(module_name, HOST_MODULE, module_length) != 0) {
        return false;
    }
    if ((grants & APP_GRANT_FILES) == 0 && field_length == strlen(FILE_WRITE_CALL) &&
        memcmp(field_name, FILE_WRITE_CALL, field_length) == 0) {
        return false;
    }
    for (size_t i = 0; i < HOST_API_COUNT; i++) {
        if (field_length == strlen(HOST_API[i].name) &&
            memcmp(field_name, HOST_API[i].name, field_length) == 0) {
            return true;
        }
    }
    for (size_t i = 0; (grants & APP_GRANT_SYSTEM) != 0 && i < SYSTEM_API_COUNT; i++) {
        if (field_length == strlen(SYSTEM_API[i].name) &&
            memcmp(field_name, SYSTEM_API[i].name, field_length) == 0) {
            return true;
        }
    }
    return false;
}

/* Every import is linked through here, the call itself in its userdata. A contract call is one
 * yield however long it takes, so m3_Yield would not see a thousand full-screen fills pass the
 * deadline. The clock is read after each call (about a microsecond, less than the call), so the
 * deadline is overrun by at most one call. */
static const void *call_host(IM3Runtime runtime, IM3ImportContext context, uint64_t *sp, void *memory)
{
    M3RawCall   function = *(const M3RawCall *)context->userdata;
    const void *trap = function(runtime, context, sp, memory);
    if (trap == m3Err_none && s_running.services != NULL &&
        s_running.services->uptime_ms() > s_running.deadline_ms) {
        return STOPPED_TOO_LONG;
    }
    return trap;
}

/* False when the module declares one of these with another signature. A function the module does
 * not import is not linked. */
static bool link_host_api(IM3Module module)
{
    for (size_t i = 0; i < HOST_API_COUNT; i++) {
        M3Result result = m3_LinkRawFunctionEx(module, HOST_MODULE, HOST_API[i].name, HOST_API[i].signature,
                                               call_host, &HOST_API[i].function);
        if (result != m3Err_none && result != m3Err_functionLookupFailed) {
            return false;
        }
    }
    for (size_t i = 0; i < SYSTEM_API_COUNT; i++) {
        M3Result result = m3_LinkRawFunctionEx(module, HOST_MODULE, SYSTEM_API[i].name,
                                               SYSTEM_API[i].signature, call_host, &SYSTEM_API[i].function);
        if (result != m3Err_none && result != m3Err_functionLookupFailed) {
            return false;
        }
    }
    return true;
}

/* Returns an export the host calls when the module has it with the contract's signature: so
 * many i32 arguments and, with `has_result`, one i32 result. The interpreter passes arguments
 * and writes results by the module's own declaration, so a differently declared export would
 * read missing arguments or write past the host's variable; such a module is not run
 * (`has_wrong_export`). */
static IM3Function find_export(app_t *app, const char *name, uint32_t arguments, bool has_result)
{
    IM3Function function = NULL;
    if (m3_FindFunction(&function, app->runtime, name) != m3Err_none) {
        return NULL;
    }
    bool is_as_agreed = m3_GetArgCount(function) == arguments &&
                        m3_GetRetCount(function) == (has_result ? 1u : 0u) &&
                        (!has_result || m3_GetRetType(function, 0) == c_m3Type_i32);
    for (uint32_t i = 0; is_as_agreed && i < arguments; i++) {
        is_as_agreed = m3_GetArgType(function, i) == c_m3Type_i32;
    }
    if (!is_as_agreed) {
        app->has_wrong_export = true;
        return NULL;
    }
    return function;
}

/* The only place a handler's result is checked: a trap stops the application. */
static void check_result(app_t *app, M3Result result)
{
    if (result != m3Err_none) {
        app->stop_reason = result;
        app->redraw_requested = true;
    }
}

/* A slow handler is logged once per instance. */
static void log_if_slow(app_t *app, const char *handler, int64_t took_ms)
{
    if (took_ms < HANDLER_SLOW_MS || app->slow_logged || app->services->log_write == NULL) {
        return;
    }
    app->slow_logged = true;
    char told[HOST_LOG_TEXT_MAX + 1];
    int  length = snprintf(told, sizeof told, "slow handler: %s took %d ms; the device waits for it", handler,
                           (int)took_ms);
    app->services->log_write(HOST_LOG_WARN, told, length < (int)sizeof told ? length : (int)sizeof told - 1);
}

/* Calls the export `name` (app_on_draw) if present; the log shows it without "app_". */
#define CALL_HANDLER(app, name, ...)                                                                         \
    do {                                                                                                     \
        IM3Function handler_ = HANDLER(app, name);                                                           \
        if ((app)->stop_reason == NULL && handler_ != NULL) {                                                \
            start_budget((app)->services);                                                                   \
            M3Result result_ = m3_CallV(handler_, ##__VA_ARGS__);                                            \
            int64_t  took_ms_ = stop_budget(&result_);                                                       \
            check_result((app), result_);                                                                    \
            log_if_slow((app), &#name[sizeof "app_" - 1], took_ms_);                                         \
        }                                                                                                    \
    } while (0)

/* Builds the runtime and loads the module; the caller releases it with app_unload() whatever
 * happens. */
static app_load_result_t load_module(app_t *app, const uint8_t *wasm, size_t wasm_size)
{
    app->environment = m3_NewEnvironment();
    app->runtime = app->environment != NULL ? m3_NewRuntime(app->environment, INTERPRETER_STACK_BYTES, app)
                                            : NULL;
    if (app->runtime == NULL) {
        return APP_ERR_NO_MEMORY;
    }

    IM3Module module = NULL;
    if (m3_ParseModule(app->environment, &module, wasm, (uint32_t)wasm_size) != m3Err_none) {
        return APP_ERR_BAD_MODULE;
    }
    M3Result load_result = m3_LoadModule(app->runtime, module);
    if (load_result != m3Err_none) {
        /* The module is freed here until it is loaded. */
        m3_FreeModule(module);
        return load_result == m3Err_mallocFailed ? APP_ERR_NO_MEMORY : APP_ERR_BAD_MODULE;
    }
    /* wasm3 treats a zero maximum as absent. Fixed zero-length memory stays fixed without changing
     * the interpreter's representation. */
    app->runtime->memory.maxPages = app->runtime->memory.numPages;
    return link_host_api(module) ? APP_OK : APP_ERR_OTHER_API;
}

/* Queries app_data_buffer() for the application's data buffer; without a valid offset the
 * application receives no data. */
static void find_data_buffer(app_t *app)
{
    IM3Function data_buffer = HANDLER(app, app_data_buffer);
    uint32_t    offset = 0;
    if (data_buffer == NULL) {
        return;
    }
    /* Same budget as any handler. */
    start_budget(app->services);
    M3Result result = m3_CallV(data_buffer);
    stop_budget(&result);
    if (result != m3Err_none) {
        check_result(app, result);
        return;
    }
    if (m3_GetResultsV(data_buffer, &offset) != m3Err_none) {
        return;
    }
    uint32_t memory_size = m3_GetMemorySize(app->runtime);
    app->has_data_buffer = offset <= memory_size && HOST_DATA_CHUNK_MAX <= memory_size - offset;
    app->data_buffer_offset = offset;
}

/* Replaces the module's English string table with the table of the device language, when the
 * application has strings, has a table for that language among its files, and the table is
 * valid and fits. Otherwise the English table stays. */
#define STRINGS_HEADER_BYTES 4
#define STRINGS_MAX_BYTES    MANIFEST_STRINGS_MAX_BYTES
/* Table layout: capacity and number of strings, two bytes each, low first; then a two-byte offset
 * per string; then the strings. */
enum { STRINGS_AT_CAPACITY = 0, STRINGS_AT_COUNT = 2, STRINGS_OFFSET_BYTES = 2 };

static uint32_t read_u16(const uint8_t *bytes)
{
    return (uint32_t)(bytes[0] | bytes[1] << 8);
}

static bool is_strings_table(const uint8_t *table, size_t bytes, uint32_t count)
{
    if (bytes < STRINGS_HEADER_BYTES + STRINGS_OFFSET_BYTES * (size_t)count || table[bytes - 1] != '\0' ||
        read_u16(table + STRINGS_AT_COUNT) != count) {
        return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        size_t offset = read_u16(table + STRINGS_HEADER_BYTES + STRINGS_OFFSET_BYTES * i);
        if (offset < STRINGS_HEADER_BYTES + STRINGS_OFFSET_BYTES * (size_t)count || offset >= bytes) {
            return false;
        }
    }
    return true;
}

static void load_strings(app_t *app)
{
    IM3Function strings_buffer = HANDLER(app, app_strings_buffer);
    const char *language = app->services->language != NULL ? app->services->language() : "en";
    uint32_t    offset = 0;
    /* After a trap in app_data_buffer or the start function, a call would run the start function
     * again on a budget of its own. */
    if (app->stop_reason != NULL || strings_buffer == NULL || strcmp(language, "en") == 0 ||
        app->services->file_size == NULL || app->services->file_read == NULL) {
        return;
    }
    start_budget(app->services);
    M3Result result = m3_CallV(strings_buffer);
    stop_budget(&result);
    if (result != m3Err_none) {
        check_result(app, result);
        return;
    }
    uint32_t memory_size = m3_GetMemorySize(app->runtime);
    uint8_t *memory = m3_GetMemory(app->runtime, NULL, 0);
    if (m3_GetResultsV(strings_buffer, &offset) != m3Err_none || memory == NULL || offset > memory_size ||
        memory_size - offset < STRINGS_HEADER_BYTES) {
        return;
    }
    uint8_t *english = memory + offset;
    uint32_t capacity = read_u16(english + STRINGS_AT_CAPACITY);
    uint32_t count = read_u16(english + STRINGS_AT_COUNT);
    if (capacity > memory_size - offset) {
        return;
    }
    char file[HOST_FILE_NAME_MAX + 1];
    snprintf(file, sizeof file, "strings.%.7s", language);
    int32_t bytes = app->services->file_size(app->name, file);
    if (bytes < STRINGS_HEADER_BYTES || (uint32_t)bytes > capacity || bytes > STRINGS_MAX_BYTES) {
        return; /* no such language, or a table that does not fit */
    }
    uint8_t *table = malloc((size_t)bytes);
    if (table == NULL) {
        return;
    }
    if (app->services->file_read(app->name, file, 0, table, bytes) == bytes &&
        is_strings_table(table, (size_t)bytes, count)) {
        /* The buffer keeps the size the module declared. */
        memcpy(english + 2, table + 2, (size_t)bytes - 2);
    }
    free(table);
}

/* The only loaded instance: memory holds one. Its area is reset on unload, so a second instance
 * loaded beside it would receive the first's memory; it is refused. */
static app_t *s_loaded;

const char *app_loaded_name(void)
{
    return s_loaded != NULL ? s_loaded->name : NULL;
}

app_load_result_t app_load(const char *name, uint32_t abi, const uint8_t *wasm, size_t wasm_size,
                           unsigned grants, const app_services_t *services, app_t **loaded)
{
    *loaded = NULL;
    if (!app_abi_supported(abi)) {
        return APP_ERR_OTHER_API;
    }
#ifdef d_m3ApplicationArea
    if (!m3_area_available()) {
        return APP_ERR_NO_AREA;
    }
#endif
    if (s_loaded != NULL) {
        /* A host fault, not the application's: logged, since the screen can only report a lack of
         * memory. */
        if (services->log_write != NULL) {
            char told[HOST_LOG_TEXT_MAX + 1];
            int  length = snprintf(told, sizeof told, "%s is not loaded: there is room for one", name);
            services->log_write(HOST_LOG_ERROR, told,
                                length < (int)sizeof told ? length : (int)sizeof told - 1);
        }
        return APP_ERR_NO_MEMORY;
    }
    app_load_result_t imports = wasm_check_module(wasm, wasm_size, grants, is_offered);
    if (imports != APP_OK) {
        return imports;
    }
    app_t *app = calloc(1, sizeof *app);
    if (app == NULL) {
        return APP_ERR_NO_MEMORY;
    }
    app->services = services;
    app->layout.w = APP_SURFACE_WIDTH;
    app->layout.h = (grants & APP_GRANT_FULLSCREEN) != 0 ? APP_SURFACE_HEIGHT : APP_CONTENT_HEIGHT;
    app->name = name;
    s_loaded = app;
    app_load_result_t result = load_module(app, wasm, wasm_size);
    if (result != APP_OK) {
        app_unload(app);
        return result;
    }

    for (int i = 0; i < EXPORT_COUNT; i++) {
        app->exports[i] = find_export(app, EXPORTS[i].name, EXPORTS[i].arguments, EXPORTS[i].has_result);
    }
    if (!app->has_wrong_export) {
        find_data_buffer(app);
        load_strings(app);
    }
    if (app->has_wrong_export) {
        app_unload(app);
        return APP_ERR_BAD_MODULE;
    }
    CALL_HANDLER(app, app_on_load);
    app->exit_requested = false;

    *loaded = app;
    return APP_OK;
}

void app_unload(app_t *app)
{
    if (app == NULL) {
        return;
    }
    if (app->runtime != NULL) {
        m3_FreeRuntime(app->runtime);
    }
    if (app->environment != NULL) {
        m3_FreeEnvironment(app->environment);
    }
    /* Every instance is the one app_load() noted. */
    assert(app == s_loaded);
    free(app);
    s_loaded = NULL;
#ifdef d_m3ApplicationArea
    /* The next application starts in an area no earlier instance has written. */
    m3_area_reset();
#endif
}

void app_attach_session(app_t *app, app_session_t *session, bool is_writable)
{
    if (app != NULL) {
        app->session = session;
        app->session_is_writable = is_writable;
        if (session != NULL) {
            if (app->screen_inversion_set && is_writable && !session->is_closed) {
                session->screen_inverted = app->screen_inverted;
            } else {
                app->screen_inverted = session->screen_inverted;
            }
        }
    }
}

void app_focus(app_t *app)
{
    CALL_HANDLER(app, app_on_focus);
    app->exit_requested = false; /* only a button or a timer may ask to leave */
}

void app_blur(app_t *app)
{
    CALL_HANDLER(app, app_on_blur);
}

void app_terminate(app_t *app)
{
    CALL_HANDLER(app, app_on_terminate);
}

bool app_handles_back(const app_t *app)
{
    return HANDLER(app, app_on_back) != NULL;
}

void app_back(app_t *app)
{
    CALL_HANDLER(app, app_on_back);
}

void app_button(app_t *app, int button, int press)
{
    CALL_HANDLER(app, app_on_button, (int32_t)BTN_EVENT(button, press));
}

void app_timer(app_t *app, int id)
{
    CALL_HANDLER(app, app_on_timer, (int32_t)id);
}

void app_draw(app_t *app, gfx_t *surface)
{
    app->surface = surface;
    surface->shade = GFX_SHADE_SOLID;
    /* An application whose required setting has no value is not asked to draw: the host says so
     * the same way for all. */
    int unset = app->has_required_settings ? app_unset_settings(app) : 0;
    if (unset > 0 && (unset & APP_SETTINGS_REQUIRED_UNSET) != 0) {
        app_ui_draw_not_set_up(surface);
    } else {
        CALL_HANDLER(app, app_on_draw);
    }
    surface->shade = GFX_SHADE_SOLID;
    app->surface = NULL;
    app->exit_requested = false;
}

void app_answer_begins(app_t *app, const host_answer_info_t *response, const struct answer_headers *headers,
                       int http_status, int item)
{
    app->is_in_answer = true;
    app->response = response;
    app->headers = headers;
    app->response_status = http_status;
    app->answer_item = item;
}

void app_answer_ends(app_t *app)
{
    app->is_in_answer = false;
    app->response = NULL;
    app->headers = NULL;
}

void app_response_policy(app_t *app, const app_manifest_t *manifest)
{
    app->response_policy = manifest->response_format;
    memcpy(app->poll_policies, manifest->poll_formats, sizeof app->poll_policies);
    app->poll_picks = manifest->poll_picks;
    app->has_required_settings = manifest->has_required_settings;
}

int app_unset_settings(app_t *app)
{
    if (!app->unset_settings_known) {
        app->unset_settings = app->services->unset_settings != NULL ? app->services->unset_settings(app->name)
                                                                    : -1;
        app->unset_settings_known = true;
    }
    return app->unset_settings;
}

void app_settings_touched(app_t *app)
{
    app->unset_settings_known = false;
}
bool app_data(app_t *app, int request, const uint8_t *data, size_t length, int flags, int status)
{
    if (length > HOST_DATA_CHUNK_MAX || app->stop_reason) {
        return false;
    }
    uint8_t *memory = m3_GetMemory(app->runtime, NULL, 0);
    if (!memory) {
        return false;
    }
    if (HANDLER(app, app_on_data) && app->has_data_buffer) {
        if (length) {
            memcpy(memory + app->data_buffer_offset, data, length);
        }
        CALL_HANDLER(app, app_on_data, (int32_t)request, (int32_t)app->data_buffer_offset, (int32_t)length,
                     (int32_t)flags, (int32_t)status);
    }
    if (app->stop_reason) {
        return false;
    }
    memory = m3_GetMemory(app->runtime, NULL, 0);
    if (!memory) {
        return false;
    }
    bool done = false;
    bool takes_pieces = HANDLER(app, app_on_data) && app->has_data_buffer;
    if (HANDLER(app, app_on_document)) {
        int      policy = request >= 0 && request < APP_POLLS_MAX ? app->poll_policies[request]
                                                                  : app->response_policy;
        int      format = answer_format(policy, app->headers, app->response);
        uint8_t *buffer = app->document_capacity ? memory + app->document_offset : NULL;
        done = document_reader_feed(&app->document, buffer, app->document_capacity, request, format, status,
                                    data, (int)length, flags, app->headers && app->headers->head_response);
        /* A document that has already failed is reported now when nothing else reads the answer:
         * the rest is not worth the one connection the device has. */
        if (!done && !takes_pieces) {
            done = document_reader_end_early(&app->document);
        }
    }
    if (done && !app->stop_reason) {
        CALL_HANDLER(app, app_on_document, (int32_t)request, (int32_t)app->document.format,
                     (int32_t)app->document.status, (int32_t)app->document.used);
    }
    return !app->stop_reason && (takes_pieces || (app->document.active && app->document.request == request));
}

bool app_data_headers(app_t *app, int request, int http_status)
{
    if (HANDLER(app, app_on_data) && app->has_data_buffer) {
        return !app->stop_reason;
    }
    return app_data(app, request, NULL, 0, HOST_DATA_FIRST, http_status);
}

void app_refresh_is_due(app_t *app, int request)
{
    if (HANDLER(app, app_on_data) && app->has_data_buffer && !app->stop_reason) {
        CALL_HANDLER(app, app_on_data, (int32_t)request, (int32_t)app->data_buffer_offset, (int32_t)0,
                     (int32_t)(HOST_DATA_FIRST | HOST_DATA_LAST), (int32_t)0);
    }
}

void app_poll_failed(app_t *app, int request, int status)
{
    if (request >= 0 && request < APP_POLLS_MAX && (app->poll_picks & (1u << request))) {
        app_values(app, request, status, NULL);
    } else {
        app_data(app, request, NULL, 0, HOST_DATA_FAILED, status);
    }
}

void app_values(app_t *app, int request, int http_status, json_pick_t *picked)
{
    app->picked = picked;
    CALL_HANDLER(app, app_on_picked, (int32_t)request, (int32_t)http_status);
    app->picked = NULL;
}

void app_alarm(app_t *app, int id)
{
    CALL_HANDLER(app, app_on_alarm, (int32_t)id);
}

void app_settings_changed(app_t *app)
{
    if ((app->document.active || app->document.ended) && app->document.request < HOST_REQUEST_FIRST) {
        app->document = (document_reader_t){ 0 };
    }
    app_settings_touched(app);
    /* The host's "Not set up" may be on the screen: the frame is drawn again whatever the handler
     * asks for. */
    if (app->has_required_settings) {
        app->redraw_requested = true;
    }
    CALL_HANDLER(app, app_on_settings);
}

void app_intent(app_t *app, int intent)
{
    CALL_HANDLER(app, app_on_intent, (int32_t)intent);
}

void app_installed(app_t *app)
{
    CALL_HANDLER(app, app_on_installed);
}

void app_updated(app_t *app)
{
    CALL_HANDLER(app, app_on_updated);
}

bool app_screen_inverted(const app_t *app)
{
    return app->screen_inverted;
}

const char *app_header_text(const app_t *app, int side)
{
    return app->header[side];
}

bool app_take_focus_request(app_t *app)
{
    bool requested = app->focus_requested;
    app->focus_requested = false;
    return requested;
}

bool app_take_redraw_request(app_t *app)
{
    bool requested = app->redraw_requested;
    app->redraw_requested = false;
    return requested;
}

int app_take_redraw_flags(app_t *app)
{
    int flags = app->redraw_flags;
    app->redraw_flags = 0;
    return flags;
}

bool app_take_exit_request(app_t *app)
{
    bool requested = app->exit_requested;
    app->exit_requested = false;
    return requested;
}

bool app_has_stopped(const app_t *app)
{
    return app->stop_reason != NULL;
}

const char *app_stop_reason(const app_t *app)
{
    return app->stop_reason != NULL ? app->stop_reason : "";
}

/* Shared with app_api_<area>.c, declared in app_internal.h */

const uint8_t *app_memory_at(IM3Runtime runtime, void *memory, uint32_t offset, int32_t length)
{
    uint32_t memory_size = m3_GetMemorySize(runtime);
    bool     inside = length >= 0 && offset <= memory_size && (uint32_t)length <= memory_size - offset;
    return inside ? (const uint8_t *)memory + offset : NULL;
}

uint8_t *app_memory_to_fill(IM3Runtime runtime, void *memory, uint32_t offset, int32_t capacity)
{
    return app_memory_at(runtime, memory, offset, capacity) != NULL ? (uint8_t *)memory + offset : NULL;
}

int32_t app_copy_value(void *destination, int32_t capacity, const void *value, size_t length)
{
    if (length > (size_t)capacity) {
        return HOST_ERR_NO_SPACE;
    }
    if (length > 0) {
        memcpy(destination, value, length);
    }
    return (int32_t)length;
}

int32_t app_counted_text_length(const void *text, int32_t length)
{
    const char *end = text != NULL && length > 0 ? memchr(text, 0, (size_t)length) : NULL;
    return end != NULL ? (int32_t)(end - (const char *)text) : length;
}

bool app_text_copy_sized(IM3Runtime runtime, void *memory, uint32_t offset, int32_t length, char *terminated,
                         int32_t capacity)
{
    const uint8_t *text = app_memory_at(runtime, memory, offset, length);
    if (text == NULL || capacity < 1) {
        return false;
    }
    int32_t        limit = capacity - 1;
    int32_t        counted = length < limit ? length : limit;
    const uint8_t *end = memchr(text, 0, (size_t)counted);
    if (end != NULL) {
        length = (int32_t)(end - text);
    } else if (length > limit) {
        length = limit;
        while (length > 0 && gfx_is_utf8_tail(text[length])) {
            length--;
        }
    }
    memcpy(terminated, text, (size_t)length);
    terminated[length] = '\0';
    return true;
}

bool app_text_copy(IM3Runtime runtime, void *memory, uint32_t offset, int32_t length,
                   char terminated[HOST_TEXT_MAX + 1])
{
    return app_text_copy_sized(runtime, memory, offset, length, terminated, HOST_TEXT_MAX + 1);
}

int32_t app_not_drawing(app_t *app)
{
    static const char WARNING[] = "a drawing call outside app_on_draw() draws nothing: "
                                  "change the state and call screen_redraw()";
    if (!app->not_drawing_logged && app->services != NULL && app->services->log_write != NULL) {
        app->not_drawing_logged = true;
        app->services->log_write(HOST_LOG_WARN, WARNING, (int)sizeof WARNING - 1);
    }
    return HOST_ERR_NOT_DRAWING;
}

bool app_file_name_copy(IM3Runtime runtime, void *memory, uint32_t offset, int32_t length,
                        char name[HOST_FILE_NAME_MAX + 1])
{
    const uint8_t *text = app_memory_at(runtime, memory, offset, length);
    length = app_counted_text_length(text, length);
    if (text == NULL || length < 1 || length > HOST_FILE_NAME_MAX) {
        return false;
    }
    for (int32_t i = 0; i < length; i++) {
        char character = (char)text[i];
        bool allowed = (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') ||
                       character == '-' || character == '_' || (character == '.' && i > 0);
        if (!allowed) {
            return false;
        }
        name[i] = character;
    }
    name[length] = '\0';
    return true;
}

const uint8_t *app_picture_at(IM3Runtime runtime, void *memory, uint32_t offset)
{
    const uint8_t *header = app_memory_at(runtime, memory, offset, GFX_PICTURE_HEADER);
    if (header == NULL || header[0] == 0 || header[1] == 0) {
        return NULL;
    }
    return app_memory_at(runtime, memory, offset, (uint32_t)gfx_picture_bytes(header));
}
