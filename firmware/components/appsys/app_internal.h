/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * Shared by app.c (loading, handlers, import table) and the contract calls by area:
 * app_api_draw.c, app_api_map.c, app_api_ui.c, app_api_data.c, app_api_time.c, app_api_sys.c.
 * Not for use outside components/appsys.
 */
#pragma once

#include "words.h"
#include "document_reader.h"
#include "app.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#ifdef d_m3ApplicationArea
#include "m3_area.h"
#endif
#include "gfx_icons.h"
#include "kit.h"
#include "list.h"
#include "notice.h"
#include "host_api.h"
#include "manifest_limits.h"
#include "qrcodegen.h"
#include "wasm3.h"
#include "units.h"

/* Exports an application may have, as the contract declares them: the host resolves each at module
 * load and refuses a module that exports one with another signature. */
typedef enum {
#define APP_EXPORT_ROW(name, arguments, has_result) EXPORT_##name,
#include "host_exports.inc"
#undef APP_EXPORT_ROW
    EXPORT_COUNT
} export_t;

#define HANDLER(app, name) ((app)->exports[EXPORT_##name])

#define APP_SURFACE_WIDTH  400
#define APP_SURFACE_HEIGHT 300
#define APP_CONTENT_HEIGHT 260

struct app {
    IM3Environment        environment;
    IM3Runtime            runtime;
    const app_services_t *services;
    const char           *name;

    IM3Function exports[EXPORT_COUNT]; /* NULL: not exported */
    /* Set only while app_on_picked() runs: what answer_value() reads. */
    json_pick_t *picked;
    /* Set only while an answer handler runs: what answer_info() and answer_item() report. */
    bool                         is_in_answer;
    const host_answer_info_t    *response;
    const struct answer_headers *headers;
    int                          response_status;
    int                          answer_item;
    document_reader_t            document;
    uint32_t                     document_offset;
    int                          document_capacity;
    uint8_t                      response_policy, poll_policies[APP_POLLS_MAX];
    uint8_t                      poll_picks;
    uint32_t                     data_buffer_offset; /* where in its memory the application takes data */
    bool                         has_data_buffer;
    /* "Not set up" is the host's to say. `unset_settings` is the answer of the service of that
     * name, asked once and again after a store write or a settings change. */
    bool has_required_settings;
    bool unset_settings_known;
    int  unset_settings;

    gfx_t  layout;  /* dimensions only, available in every handler */
    gfx_t *surface; /* set only while app_on_draw() runs */
    bool   redraw_requested;
    bool   screen_inverted;
    bool   screen_inversion_set;
    bool   not_drawing_logged; /* once per instance */
    bool   slow_logged;        /* once per instance: a handler that took too long */
    bool   has_wrong_export;   /* a handler declared otherwise than the contract has it */
    int    redraw_flags;       /* HOST_REDRAW_*, of every request since the last take */
    bool   exit_requested;
    bool   focus_requested;
    /* What it put into the host's header; empty leaves a side to the host. */
    char           header[HOST_HEADER_RIGHT + 1][HOST_HEADER_TEXT_MAX + 1];
    const char    *stop_reason; /* NULL while the application is alive */
    app_session_t *session;     /* its scene's; NULL for none */
    bool           session_is_writable;
};

_Static_assert(HOST_INK == GFX_SHADE_SOLID, "an application's ink is the solid shade");
_Static_assert(HOST_FONT_TEXT == GFX_FONT_TEXT && HOST_FONT_MEDIUM == GFX_FONT_MEDIUM &&
                   HOST_FONT_LARGE == GFX_FONT_LARGE && HOST_FONT_DISPLAY == GFX_FONT_DISPLAY &&
                   HOST_FONT_HUGE == GFX_FONT_HUGE && HOST_FONT_SMALL == GFX_FONT_SMALL,
               "applications name the fonts by the numbers gfx gives them");

/* The font an application names, HOST_FONT_TABULAR or not. */
static inline const gfx_font_t *font_by_id(int32_t font)
{
    return gfx_font((gfx_font_id_t)(font & ~HOST_FONT_TABULAR));
}

static inline bool is_tabular(int32_t font)
{
    return (font & HOST_FONT_TABULAR) != 0;
}

/* An offset and a length from the application, which is not trusted, as a place in its memory; NULL
 * when any of it lies outside. */
const uint8_t *app_memory_at(IM3Runtime runtime, void *memory, uint32_t offset, int32_t length);

/* The same for memory the host is about to fill for the application. */
uint8_t *app_memory_to_fill(IM3Runtime runtime, void *memory, uint32_t offset, int32_t capacity);

/* A value given whole or not at all: its length, or HOST_ERR_NO_SPACE with nothing copied when
 * `capacity` is smaller. No terminator is added. */
int32_t app_copy_value(void *destination, int32_t capacity, const void *value, size_t length);

/* The application's bytes as a terminated string for the drawing code. False when they are not the
 * application's to give. */
int32_t app_counted_text_length(const void *text, int32_t length);
bool app_text_copy_sized(IM3Runtime runtime, void *memory, uint32_t offset, int32_t length, char *terminated,
                         int32_t capacity);
bool app_text_copy(IM3Runtime runtime, void *memory, uint32_t offset, int32_t length,
                   char terminated[HOST_TEXT_MAX + 1]);

/* Far beyond any surface, and small enough that a sum of two cannot overflow: a coordinate or size
 * outside it is refused. */
#define COORDINATE_LIMIT 4096

static inline bool is_drawable(int32_t coordinate)
{
    return coordinate >= -COORDINATE_LIMIT && coordinate <= COORDINATE_LIMIT;
}

#define APP_OF(runtime) ((app_t *)m3_GetUserData(runtime))

/* An import as wasm3 calls it, for the m3Api* macros. Not every import needs all four arguments. */
#define MAYBE_UNUSED __attribute__((unused))
#define HOST_FUNCTION(name)                                                                                  \
    const void *app_api_##name(IM3Runtime runtime MAYBE_UNUSED, IM3ImportContext _ctx MAYBE_UNUSED,          \
                               uint64_t *_sp MAYBE_UNUSED, void *_mem MAYBE_UNUSED)

/* Every contract call, implemented in app_api_<area>.c. */
#define HOST_IMPORT_ROW(name, signature) HOST_FUNCTION(name);
#include "host_imports.inc"
#include "system_imports.inc"
#undef HOST_IMPORT_ROW

/* Which settings without a default have no value (see app_services_t.unset_settings), asked once
 * per change. app_settings_touched(): a value may have changed. */
int  app_unset_settings(app_t *app);
void app_settings_touched(app_t *app);
/* The notice of an application that is not set up, on the whole surface. */
void app_ui_draw_not_set_up(gfx_t *surface);

/* A drawing call outside a draw handler draws nothing, and an application that ignores its return
 * shows an empty screen without a reason: logged once per instance. */
int32_t app_not_drawing(app_t *app);

/* A file name from the application, terminated; false when it is not application memory or not a
 * valid file name. */
bool app_file_name_copy(IM3Runtime runtime, void *memory, uint32_t offset, int32_t length,
                        char name[HOST_FILE_NAME_MAX + 1]);

/* A picture in application memory, whole: its two bytes of size and every row they promise. */
const uint8_t *app_picture_at(IM3Runtime runtime, void *memory, uint32_t offset);
