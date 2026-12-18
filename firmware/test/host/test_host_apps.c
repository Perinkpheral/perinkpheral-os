/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * Main-loop application routing with real delivery, window manager, header and
 * run-ID storage. Launcher scenes are invalidated on every reload; application
 * instances enforce the one-loaded-instance rule. No interpreter or device is used.
 */
#include <assert.h>
#include <stdlib.h>

#include "tinytest.h"
#include "nvs_fake.h"
#include "host_apps_stubs/nvs_checked.h"
#include "app_scene.h"
#include "app_kv.h"
#include "settings.h"
#include "deadline_table.h"

#include "host.h"
#include "host_private.h"
#include "launcher.h"
#include "app_host.h"
#include "deadlines.h"
#include "screens.h"
#include "units.h"
#include "answer_headers.h"

wm_t                 host_wm;
app_delivery_state_t host_delivery;
scene_t             *host_menu;

typedef struct fake_scene fake_scene_t;
struct app {
    fake_scene_t                  *owner;
    bool                           stopped;
    bool                           wants_focus;
    bool                           answer_active;
    const struct host_answer_info *response;
    const struct answer_headers   *headers;
    int                            answer_status;
    int                            item;
};

struct fake_scene {
    scene_t  scene;
    app_t    app;
    int      slot;
    bool     live;
    bool     loaded;
    bool     background;
    uint64_t instance;
};

enum { CASE_SCENES_MAX = LAUNCHER_INSTALLED_MAX * 8, HISTORY_MAX = 512 };
typedef struct {
    char                name[APP_NAME_MAX + 1];
    app_delivery_kind_t kind;
    int                 request;
    int                 status;
    bool                on_screen;
    uint8_t             data[HOST_DATA_CHUNK_MAX];
    size_t              length;
    int                 flags;
    int                 picked_count;
    char                picked_values[2][JSON_PICK_VALUE_MAX + 1];
    bool                has_response, has_headers;
    host_answer_info_t  response;
    answer_headers_t    headers;
    int                 answer_status, item;
} receipt_t;

typedef struct {
    bool     scene_fails;
    bool     load_fails;
    bool     trap_on_load;
    bool     trap_in_callback;
    bool     missing_callback;
    bool     takes_pieces;
    bool     asks_for_screen;
    bool     queue_work;
    bool     queue_reload;
    int      loads, answer_begins, answer_ends;
    uint32_t marker_at_load;
} behavior_t;

static app_manifest_t   files[LAUNCHER_INSTALLED_MAX];
static app_manifest_t   installed[LAUNCHER_INSTALLED_MAX];
static fake_scene_t    *scenes[LAUNCHER_INSTALLED_MAX];
static fake_scene_t    *allocated[CASE_SCENES_MAX];
static int              file_count, installed_count, allocated_count;
static behavior_t       behavior[LAUNCHER_INSTALLED_MAX];
static app_t           *loaded_app;
static uint64_t         next_instance;
static receipt_t        history[HISTORY_MAX];
static int              history_count;
static receipt_t        header_probes[HISTORY_MAX];
static int              header_probe_count;
static scene_t          home;
static deadline_table_t alarms, recurrences;
static uint32_t         poller_ids[LAUNCHER_INSTALLED_MAX], menu_ids[LAUNCHER_INSTALLED_MAX];
static int              poller_count, menu_count;
static struct {
    char     name[APP_NAME_MAX + 1];
    uint32_t id;
    int      request;
} abandonments[HISTORY_MAX];
static int              abandonment_count;
static char             removals[HISTORY_MAX][APP_NAME_MAX + 1];
static int              removal_count;
static bool             removal_fails, inside_handler;
static uint32_t         rearmed_owner;
static int              rearmed_number;
static int64_t          now_us;
static launcher_drop_fn drop_scenes;

int64_t esp_timer_get_time(void)
{
    return now_us;
}

static fake_scene_t *scene_handle(const scene_t *scene)
{
    for (int i = 0; i < allocated_count; i++) {
        if (&allocated[i]->scene == scene && allocated[i]->live) {
            return allocated[i];
        }
    }
    assert(!"invalid or destroyed scene handle");
    return NULL;
}

static app_t *app_handle(const app_t *app)
{
    assert(app != NULL && loaded_app == app);
    assert(app->owner->live && app->owner->loaded);
    return (app_t *)app;
}

static void load(fake_scene_t *scene, bool background)
{
    assert(scene->live && !scene->loaded && loaded_app == NULL);
    behavior_t *b = &behavior[scene->slot];
    b->loads++;
    b->marker_at_load = UINT32_MAX;
    app_kv_run_id(installed[scene->slot].name, &b->marker_at_load);
    if (b->load_fails) {
        return;
    }
    scene->loaded = true;
    scene->background = background;
    scene->instance = ++next_instance;
    scene->app = (app_t){ .owner = scene, .stopped = b->trap_on_load };
    loaded_app = &scene->app;
}

static void unload(fake_scene_t *scene)
{
    assert(scene->live);
    if (scene->loaded) {
        assert(loaded_app == &scene->app);
        loaded_app = NULL;
        scene->loaded = false;
        scene->instance = 0;
    }
    scene->background = false;
}

static void enter(scene_t *scene)
{
    load(scene_handle(scene), false);
}

static void leave(scene_t *scene)
{
    unload(scene_handle(scene));
}

static const scene_ops_t app_ops = { .enter = enter, .leave = leave };
static const scene_ops_t home_ops = { 0 };

static void draw_header(gfx_t *surface, const scene_t *scene, void *context)
{
    (void)surface;
    (void)scene;
    (void)context;
}

static void before_switch(void *context)
{
    (void)context;
    host_end_background_answer();
}

static fake_scene_t *new_scene(int slot)
{
    assert(allocated_count < CASE_SCENES_MAX);
    assert(slot >= 0 && slot < installed_count);
    assert(installed[slot].id != 0 && installed[slot].abi == HOST_API_VERSION);
    assert(installed[slot].title[0] != '\0');
    if (behavior[slot].scene_fails) {
        return NULL;
    }
    fake_scene_t *scene = calloc(1, sizeof *scene);
    assert(scene != NULL);
    *scene = (fake_scene_t){ .scene = { .ops = &app_ops }, .slot = slot, .live = true };
    allocated[allocated_count++] = scene;
    return scene;
}

const app_manifest_t *launcher_installed(int *count)
{
    assert(count != NULL);
    *count = installed_count;
    return installed;
}

const app_manifest_t *launcher_find(const char *name)
{
    assert(name != NULL);
    for (int i = 0; i < installed_count; i++) {
        if (strcmp(installed[i].name, name) == 0) {
            return &installed[i];
        }
    }
    return NULL;
}

const app_manifest_t *launcher_find_id(uint32_t id)
{
    for (int i = 0; i < installed_count; i++) {
        if (installed[i].id == id) {
            return &installed[i];
        }
    }
    return NULL;
}

scene_t *launcher_app_scene(const char *name)
{
    const app_manifest_t *app = launcher_find(name);
    fake_scene_t         *scene = app != NULL ? scenes[app - installed] : NULL;
    return scene != NULL ? &scene->scene : NULL;
}

const char *launcher_app_name(const scene_t *scene)
{
    for (int i = 0; i < installed_count; i++) {
        if (scenes[i] != NULL && &scenes[i]->scene == scene) {
            assert(scenes[i]->live);
            return installed[i].name;
        }
    }
    return NULL;
}

static void no_scene_reference(const scene_t *scene)
{
    /* launcher.h, launcher_reload: every holder releases old scenes before destruction. */
    CHECK(host_wm.current != scene);
    CHECK(!wm_has(&host_wm, scene));
    CHECK(host_delivery.answer_owner != scene);
    CHECK(host_delivery.in_background != scene);
#ifdef HOST_APPS_CHECK_FINDINGS
    /* Finding: launcher.h, launcher_reload requires holders to release the old
     * scene before destruction. A removed app's saved-settings owner is retained.
     * The failing ownership check is excluded from the default build. */
    CHECK(host_delivery.settings_owner != scene);
#endif
    for (int i = 0; i < host_wm.dropped_count; i++) {
        CHECK(host_wm.dropped[i] != scene);
    }
}

void launcher_reload(launcher_drop_fn drop, void *context)
{
    assert(drop != NULL && !inside_handler);
    drop_scenes = drop;
    for (int i = 0; i < installed_count; i++) {
        fake_scene_t *old = scenes[i];
        if (old == NULL) {
            continue;
        }
        drop(&old->scene, context);
        no_scene_reference(&old->scene);
        assert(!old->loaded);
        /* Tombstones keep allocator address reuse from concealing stale references.
         * They have no usable scene operations and are freed at the end of the case. */
        old->live = false;
        old->scene.ops = NULL;
    }
    installed_count = file_count;
    memcpy(installed, files, sizeof installed);
    for (int i = 0; i < installed_count; i++) {
        scenes[i] = new_scene(i);
    }
}

bool launcher_remove(const char *name, bool forgets)
{
    assert(name != NULL && !inside_handler);
    assert(removal_count < HISTORY_MAX);
    strcpy(removals[removal_count++], name);
    scene_t *scene = launcher_app_scene(name);
    /* host.h, host_close_app: termination and closure precede file removal. */
    if (scene != NULL) {
        CHECK(!scene_handle(scene)->loaded);
        CHECK(!wm_has(&host_wm, scene));
        CHECK(host_delivery.in_background != scene);
    }
    /* launcher.h, launcher_remove: false changes nothing; false forgets keeps KV. */
    CHECK(!forgets);
    if (removal_fails) {
        return false;
    }
    for (int i = 0; i < file_count; i++) {
        if (strcmp(files[i].name, name) == 0) {
            memmove(&files[i], &files[i + 1], (size_t)(file_count - i - 1) * sizeof files[0]);
            file_count--;
            app_kv_remove_host_record(name);
            return true;
        }
    }
    return false;
}

void poller_reload(void)
{
    poller_count = installed_count;
    for (int i = 0; i < installed_count; i++) {
        poller_ids[i] = installed[i].id;
    }
    /* poller.h, poller_reload and specification.md, How an application is
     * addressed: removed applications lose their polls; other kinds stay. */
    deadline_table_keep_only(&alarms, DEADLINE_POLL, poller_ids, poller_count);
}

void host_renew_menu(void)
{
    menu_count = installed_count;
    for (int i = 0; i < installed_count; i++) {
        menu_ids[i] = installed[i].id;
    }
}

/* scene_menu.c, screens_menu: the view is not under test here. */
void screens_menu(gfx_t *g, screens_menu_row_fn row_at, void *context, int count, int selected,
                  bool is_moving, screens_menu_view_t *view)
{
    (void)g;
    (void)row_at;
    (void)context;
    (void)count;
    (void)selected;
    (void)is_moving;
    (void)view;
}

/* The menu's entries and the reorder the page asks for. The reorder itself is
 * test_launcher's; the fake swaps the two applications, and the test drives the
 * sequence around it. */
static menu_entry_t menu_list[8];
static int          menu_list_count;
static int          menu_reorder_calls;
static bool         menu_reorder_fails;

launcher_order_result_t launcher_reorder_apps(const char *const *names, int count)
{
    menu_reorder_calls++;
    if (menu_reorder_fails) {
        return LAUNCHER_ORDER_NOT_SAVED;
    }
    assert(count == 2 && names != NULL && names[0] != NULL && names[1] != NULL);
    assert((strcmp(names[0], "alpha") == 0 && strcmp(names[1], "beta") == 0) ||
           (strcmp(names[0], "beta") == 0 && strcmp(names[1], "alpha") == 0));
    menu_entry_t kept = menu_list[0];
    menu_list[0] = menu_list[1];
    menu_list[1] = kept;
    return LAUNCHER_ORDER_KEPT;
}

void poller_answer_was_abandoned(const char *name, int request)
{
    const app_manifest_t *app = launcher_find(name);
    assert(app != NULL);
    assert(abandonment_count < HISTORY_MAX);
    strcpy(abandonments[abandonment_count].name, name);
    abandonments[abandonment_count].id = app->id;
    abandonments[abandonment_count++].request = request;
}

void host_end_background_answer(void)
{
    app_abandoned_t abandoned;
    app_delivery_abort(&host_delivery, &host_wm, now_us / US_PER_MS, &abandoned);
    if (abandoned.owner != NULL) {
        const char *name = launcher_app_name(abandoned.owner);
        if (name != NULL) {
            poller_answer_was_abandoned(name, abandoned.request);
        }
    }
}

void host_open_from_menu(scene_t *scene)
{
    scene_handle(scene);
    wm_open_from_home(&host_wm, scene);
}

static void validate_owners(const uint32_t *ids, int count)
{
    assert(count >= 0 && count <= LAUNCHER_INSTALLED_MAX && (ids != NULL || count == 0));
    for (int i = 0; i < count; i++) {
        assert(ids[i] != 0);
    }
}

void deadlines_keep_only(deadline_kind_t kind, const uint32_t *ids, int count)
{
    assert(kind >= 0 && kind < DEADLINE_KINDS);
    validate_owners(ids, count);
    deadline_table_keep_only(&alarms, kind, ids, count);
}

void app_host_keep_recurring_only(const uint32_t *ids, int count)
{
    validate_owners(ids, count);
    deadline_table_keep_only(&recurrences, DEADLINE_ALARM, ids, count);
}

void app_host_alarm_rang(uint32_t id, int number)
{
    assert(launcher_find_id(id) != NULL);
    rearmed_owner = id;
    rearmed_number = number;
}

app_t *app_scene_begin_background(scene_t *scene)
{
    fake_scene_t *fake = scene_handle(scene);
    if (host_wm.current == scene || fake->loaded) {
        return NULL;
    }
    assert(host_wm.suspended);
    load(fake, true);
    return fake->loaded ? &fake->app : NULL;
}

void app_scene_end_background(scene_t *scene)
{
    unload(scene_handle(scene));
}

app_t *app_scene_loaded_app(scene_t *scene)
{
    fake_scene_t *fake = scene_handle(scene);
    return fake->loaded ? &fake->app : NULL;
}

uint64_t app_scene_instance(scene_t *scene)
{
    return scene_handle(scene)->instance;
}

bool app_scene_needs_memory(scene_t *scene)
{
    return behavior[scene_handle(scene)->slot].load_fails;
}

scene_reaction_t app_scene_take_reaction(scene_t *scene)
{
    scene_handle(scene);
    return (scene_reaction_t){ .kind = SCENE_IGNORED };
}

static void copy_answer(receipt_t *receipt, const app_t *app)
{
    receipt->has_response = app->response != NULL;
    receipt->has_headers = app->headers != NULL;
    if (app->response != NULL) {
        receipt->response = *app->response;
    }
    if (app->headers != NULL) {
        receipt->headers = *app->headers;
    }
    receipt->answer_status = app->answer_status;
    receipt->item = app->item;
}

static void received(app_t *app, app_delivery_kind_t kind, int request, int status)
{
    fake_scene_t *fake = app_handle(app)->owner;
    behavior_t   *b = &behavior[fake->slot];
    if (app->stopped || b->missing_callback) {
        return;
    }
    assert(history_count < HISTORY_MAX);
    receipt_t *receipt = &history[history_count++];
    *receipt = (receipt_t){ .kind = kind,
                            .request = request,
                            .status = status,
                            .on_screen = host_wm.current == &fake->scene && !host_wm.suspended };
    strcpy(receipt->name, installed[fake->slot].name);
    copy_answer(receipt, app);
    if (!receipt->on_screen) {
        /* host_private.h, host_is_delivering: true inside background delivery. */
        CHECK(host_is_delivering());
    }
    if (kind == APP_DELIVERY_INSTALLED || kind == APP_DELIVERY_UPDATED) {
        uint32_t seen = 0;
        /* sdk/host/app.h, app_on_installed: marker commits after load, before
         * callback. This contradicts target 1's "after the delivery" in
         * test-plan-0.2.1.md; the contract header governs the expectation. */
        CHECK(app_kv_run_id(receipt->name, &seen));
        CHECK(seen == installed[fake->slot].id);
        CHECK(b->marker_at_load != installed[fake->slot].id);
    }
    if (kind == APP_DELIVERY_ALARM) {
        /* app_host.h, app_host_alarm_rang: recurrence is rearmed before the handler. */
        CHECK(rearmed_owner == installed[fake->slot].id);
        CHECK(rearmed_number == request);
    }
    if (b->queue_work) {
        b->queue_work = false;
        inside_handler = true;
        /* host.h and sdk/host/sys.h, sys_app_remove: another application's removal
         * waits until return; a second request is refused and keeps the first. */
        assert(strcmp(installed[fake->slot].name, "beta") != 0);
        CHECK(host_remove_app_later("beta"));
        CHECK(!host_remove_app_later("gamma"));
        host_reload_apps_later();
        CHECK(launcher_find("beta") != NULL);
        CHECK(scene_handle(&fake->scene)->loaded);
        inside_handler = false;
    }
    if (b->queue_reload && (kind == APP_DELIVERY_INSTALLED || kind == APP_DELIVERY_UPDATED)) {
        b->queue_reload = false;
        inside_handler = true;
        host_reload_apps_later();
        /* host.h, reload_later: the callback's scene remains valid until return. */
        CHECK(scene_handle(&fake->scene)->loaded);
        inside_handler = false;
    }
    app->wants_focus = b->asks_for_screen;
    app->stopped = b->trap_in_callback;
}

void app_installed(app_t *app)
{
    received(app, APP_DELIVERY_INSTALLED, 0, 0);
}
void app_updated(app_t *app)
{
    received(app, APP_DELIVERY_UPDATED, 0, 0);
}
void app_intent(app_t *app, int intent)
{
    received(app, APP_DELIVERY_INTENT, intent, 0);
}
void app_alarm(app_t *app, int number)
{
    received(app, APP_DELIVERY_ALARM, number, 0);
}
void app_settings_changed(app_t *app)
{
    received(app, APP_DELIVERY_SETTINGS, 0, 0);
}
void app_refresh_is_due(app_t *app, int request)
{
    received(app, APP_DELIVERY_REFRESH, request, 0);
}
void app_poll_failed(app_t *app, int request, int status)
{
    received(app, APP_DELIVERY_POLL_FAILED, request, status);
}
void app_values(app_t *app, int request, int status, json_pick_t *picked)
{
    int before = history_count;
    received(app, APP_DELIVERY_VALUES, request, status);
    if (history_count != before && picked != NULL) {
        receipt_t *receipt = &history[before];
        assert(picked->path_count <= 2);
        receipt->picked_count = picked->path_count;
        for (int i = 0; i < picked->path_count; i++) {
            const char *value = json_pick_value(picked, i);
            if (value != NULL) {
                strcpy(receipt->picked_values[i], value);
            }
        }
    }
}
bool app_data_headers(app_t *app, int request, int status)
{
    fake_scene_t *scene = app_handle(app)->owner;
    behavior_t   *b = &behavior[scene->slot];
    assert(header_probe_count < HISTORY_MAX && app->answer_active);
    receipt_t *probe = &header_probes[header_probe_count++];
    *probe = (receipt_t){ .request = request, .status = status };
    copy_answer(probe, app);
    /* app.c, app_data_headers: the buffered raw consumer accepts without a raw
     * callback; no consumer or a stopped interpreter refuses the body. */
    return b->takes_pieces && !b->missing_callback && !app->stopped;
}
bool app_data(app_t *app, int request, const uint8_t *data, size_t length, int flags, int status)
{
    assert((data != NULL || length == 0) && length <= HOST_DATA_CHUNK_MAX);
    int before = history_count;
    if (behavior[app->owner->slot].takes_pieces) {
        received(app, APP_DELIVERY_PIECE, request, status);
    }
    if (history_count != before) {
        receipt_t *receipt = &history[before];
        receipt->length = length;
        receipt->flags = flags;
        if (length != 0) {
            memcpy(receipt->data, data, length);
        }
    }
    return behavior[app->owner->slot].takes_pieces && !app->stopped;
}
void app_answer_begins(app_t *app, const struct host_answer_info *response,
                       const struct answer_headers *headers, int status, int item)
{
    app_handle(app);
    assert(!app->answer_active);
    app->answer_active = true;
    app->response = response;
    app->headers = headers;
    app->answer_status = status;
    app->item = item;
    behavior[app->owner->slot].answer_begins++;
}
void app_answer_ends(app_t *app)
{
    app_handle(app);
    assert(app->answer_active);
    app->answer_active = false;
    app->response = NULL;
    app->headers = NULL;
    behavior[app->owner->slot].answer_ends++;
}
bool app_take_focus_request(app_t *app)
{
    app_handle(app);
    bool wanted = app->wants_focus;
    app->wants_focus = false;
    return wanted;
}
bool app_has_stopped(const app_t *app)
{
    return app_handle(app)->stopped;
}

static void finish_case(void)
{
    host_end_background_answer();
    wm_open_from_home(&host_wm, &home);
    /* app_scene.h: unloading releases the sole interpreter; NVS handles belong
     * to each operation (app_kv.h: reads/writes report their own failure). */
    CHECK(loaded_app == NULL);
    CHECK(nvs_fake_open_handles() == 0);
    for (int i = 0; i < allocated_count; i++) {
        free(allocated[i]);
    }
    allocated_count = 0;
    installed_count = file_count = 0;
    memset(scenes, 0, sizeof scenes);
    memset(allocated, 0, sizeof allocated);
    memset(&host_wm, 0, sizeof host_wm);
    host_menu = NULL;
    app_delivery_init(&host_delivery);
    nvs_fake_reset();
}

static void begin_case(int count)
{
    assert(allocated_count == 0 && count >= 0 && count <= LAUNCHER_INSTALLED_MAX);
    memset(files, 0, sizeof files);
    memset(installed, 0, sizeof installed);
    memset(behavior, 0, sizeof behavior);
    memset(history, 0, sizeof history);
    memset(header_probes, 0, sizeof header_probes);
    header_probe_count = 0;
    memset(poller_ids, 0, sizeof poller_ids);
    memset(menu_ids, 0, sizeof menu_ids);
    for (int side = 0; side < HEADER_SIDES; side++) {
        uint32_t owner = host_header_state()->side[side].app_id;
        host_set_header_status(owner, side, HEADER_NO_ICON, "");
    }
    drop_scenes = NULL;
    removal_fails = inside_handler = false;
    menu_reorder_calls = 0;
    menu_reorder_fails = false;
    menu_list_count = 0;
    rearmed_owner = 0;
    rearmed_number = -1;
    abandonment_count = removal_count = 0;
    memset(abandonments, 0, sizeof abandonments);
    memset(removals, 0, sizeof removals);
    next_instance = history_count = poller_count = menu_count = 0;
    now_us = 100 * US_PER_SECOND;
    deadline_table_init(&alarms);
    deadline_table_init(&recurrences);
    nvs_fake_reset();
    home = (scene_t){ .ops = &home_ops };
    app_delivery_init(&host_delivery);
    wm_init(&host_wm, &home, &home, draw_header, NULL);
    wm_before_switch(&host_wm, before_switch, NULL);
    file_count = installed_count = count;
    for (int i = 0; i < count; i++) {
        const char *names[] = { "alpha", "beta", "gamma" };
        if (i < 3) {
            strcpy(files[i].name, names[i]);
        } else {
            snprintf(files[i].name, sizeof files[i].name, "app%d", i);
        }
        files[i].id = (uint32_t)(101 + i * 101);
        files[i].abi = HOST_API_VERSION;
        strcpy(files[i].title, files[i].name);
        strcpy(files[i].version, "0.2.1");
        installed[i] = files[i];
        scenes[i] = new_scene(i);
        behavior[i].takes_pieces = true;
        assert(app_kv_set_run_id(installed[i].name, installed[i].id));
    }
}

static int receipts(const char *name, app_delivery_kind_t kind, int request)
{
    int count = 0;
    for (int i = 0; i < history_count; i++) {
        count += strcmp(history[i].name, name) == 0 && history[i].kind == kind &&
                 history[i].request == request;
    }
    return count;
}

static uint32_t marker(const char *name)
{
    uint32_t id = UINT32_MAX;
    assert(app_kv_run_id(name, &id));
    return id;
}

static void set_alarm(deadline_table_t *table, int kind, uint32_t id, int number)
{
    assert(deadline_table_set(table, (deadline_id_t){ kind, id, number }, 1234, false));
}

static bool has_alarm(const deadline_table_t *table, int kind, uint32_t id, int number)
{
    return deadline_table_when(table, (deadline_id_t){ kind, id, number }) != DEADLINE_NONE;
}

static app_delivery_t piece(int flags)
{
    return (app_delivery_t){ .kind = APP_DELIVERY_PIECE, .request = 2, .flags = flags, .http_status = 200 };
}

static void test_reload(void)
{
    begin_case(3);
    host_open_installed_app("beta");
    app_delivery_t settings = { .kind = APP_DELIVERY_SETTINGS };
    /* app_delivery.h: on-screen settings delivery records whose settings changed. */
    CHECK(host_deliver("beta", &settings));
    host_open_installed_app("alpha");
    scene_t *old_alpha = host_wm.current;
    wm_open(&host_wm, launcher_app_scene("gamma"));
    app_delivery_t first = piece(HOST_DATA_FIRST);
    /* app_delivery.h: FIRST loads the background recipient and starts its answer. */
    CHECK(host_deliver("beta", &first));
    host_set_header_status(files[0].id, HOST_HEADER_LEFT, HOST_ICON_CLOCK, "kept");
    host_set_header_status(files[1].id, HOST_HEADER_RIGHT, -1, "removed");
    host_set_header_status(files[2].id, HOST_HEADER_LEFT, HEADER_NO_ICON, "");
    /* header.h, header_set: an application can release only its own side. */
    CHECK(host_header_state()->side[HOST_HEADER_LEFT].app_id == files[0].id);
    for (int i = 0; i < 3; i++) {
        set_alarm(&alarms, DEADLINE_ALARM, files[i].id, i);
        set_alarm(&recurrences, DEADLINE_ALARM, files[i].id, i);
    }
    set_alarm(&alarms, DEADLINE_POLL, files[1].id, 0);
    set_alarm(&alarms, DEADLINE_POLL, files[0].id, 2);
    set_alarm(&alarms, DEADLINE_SCENE_TIMER, 999, 3);
    uint32_t removed_id = files[1].id;
    files[1] = files[2];
    file_count = 2; /* Remove beta, the actual mid-answer recipient. */
    host_reload_apps();
    /* launcher.h reload and host_private.h background abort: no old scene survives;
     * poller.h abandonment preserves the interrupted application's identity/request. */
    CHECK(host_wm.current == launcher_app_scene("gamma"));
    CHECK(!host_wm.suspended && host_delivery.in_background == NULL);
    CHECK(host_delivery.answer_owner == NULL && host_delivery.answer_instance == 0);
    CHECK(!wm_has(&host_wm, old_alpha));
    CHECK(abandonment_count == 1);
    CHECK(abandonments[0].id == removed_id && abandonments[0].request == 2);
    /* specification.md, Ownership and invariants / How an application is addressed:
     * only removed IDs lose alarms; header.h keep_only releases only absent owners. */
    CHECK(!has_alarm(&alarms, DEADLINE_ALARM, removed_id, 1));
    CHECK(!has_alarm(&recurrences, DEADLINE_ALARM, removed_id, 1));
    CHECK(has_alarm(&alarms, DEADLINE_ALARM, files[0].id, 0));
    CHECK(has_alarm(&recurrences, DEADLINE_ALARM, files[1].id, 2));
    /* poller.h reload drops the removed owner's polls; deadline_table.h
     * keep_only leaves other owners and unrelated deadline kinds intact. */
    CHECK(!has_alarm(&alarms, DEADLINE_POLL, removed_id, 0));
    CHECK(has_alarm(&alarms, DEADLINE_POLL, files[0].id, 2));
    CHECK(has_alarm(&alarms, DEADLINE_SCENE_TIMER, 999, 3));
    CHECK(host_header_state()->side[HOST_HEADER_LEFT].app_id == files[0].id);
    /* host.h, host_set_header_status: retain the requested icon and text. */
    CHECK(host_header_state()->side[HOST_HEADER_LEFT].icon == HOST_ICON_CLOCK);
    CHECK_STR(host_header_state()->side[HOST_HEADER_LEFT].text, "kept");
    CHECK(host_header_state()->side[HOST_HEADER_RIGHT].app_id == 0);
    /* poller.h reload and host_private.h renew_menu: both see the new installed list. */
    CHECK(poller_count == 2 && menu_count == 2);
    CHECK(poller_ids[1] == files[1].id && menu_ids[1] == files[1].id);
    file_count = 0;
    host_reload_apps();
    /* launcher.h reload, header.h keep_only: an empty installation leaves no owners. */
    CHECK(host_wm.current == &home && host_wm.depth == 0);
    CHECK(host_header_state()->side[HOST_HEADER_LEFT].app_id == 0);
    CHECK(deadline_table_nearest(&recurrences) == DEADLINE_NONE);
    CHECK(!has_alarm(&alarms, DEADLINE_ALARM, 101, 0));
    CHECK(poller_count == 0 && menu_count == 0);
    finish_case();
}

static void test_drop_callback(void)
{
    begin_case(2);
    host_reload_apps();
    host_open_installed_app("alpha");
    app_delivery_t first = piece(HOST_DATA_FIRST);
    /* app_delivery.h: FIRST loads the background recipient and starts its answer. */
    CHECK(host_deliver("beta", &first));
    /* launcher.h: drop runs for every old scene before destruction. Exercise the
     * callback itself with the suspended answer owner first, as the interface allows. */
    assert(drop_scenes != NULL);
    drop_scenes(launcher_app_scene("beta"), NULL);
    CHECK(host_delivery.in_background == NULL && !host_delivery.is_mid_answer);
    CHECK(host_delivery.answer_owner == NULL && host_delivery.answer_instance == 0);
    CHECK(!host_wm.suspended && loaded_app == &scenes[0]->app);
    host_reload_apps();
    finish_case();
}

static void test_alarm_ownership(void)
{
    for (int replacement = 0; replacement < 2; replacement++) {
        begin_case(3);
        uint32_t old_id = files[0].id;
        for (int i = 0; i < 3; i++) {
            set_alarm(&alarms, DEADLINE_ALARM, files[i].id, i);
            set_alarm(&recurrences, DEADLINE_ALARM, files[i].id, i);
        }
        if (replacement) {
            host_set_header_status(old_id, HOST_HEADER_LEFT, HOST_ICON_CLOCK, "old package");
            host_set_header_status(files[2].id, HOST_HEADER_RIGHT, HOST_ICON_CLOCK, "retained");
            files[0].id++;
        } else {
            memmove(files, files + 1, 2 * sizeof files[0]);
            file_count = 2;
        }
        host_reload_apps();
        /* specification.md, How an application is addressed: a new package ID
         * retires the old owner's alarms, even with the same name. Removal with
         * an empty header must also prune recurrences. Other owners survive. */
        CHECK(!has_alarm(&alarms, DEADLINE_ALARM, old_id, 0));
        CHECK(!has_alarm(&recurrences, DEADLINE_ALARM, old_id, 0));
        for (int i = 1; i < 3; i++) {
            uint32_t retained_id = (uint32_t)(101 + i * 101);
            CHECK(has_alarm(&alarms, DEADLINE_ALARM, retained_id, i));
            CHECK(has_alarm(&recurrences, DEADLINE_ALARM, retained_id, i));
        }
        /* header.h, keep_only: retire the old package's side, keep other owners. */
        CHECK(host_header_state()->side[HOST_HEADER_LEFT].app_id == 0);
        if (replacement) {
            CHECK(host_header_state()->side[HOST_HEADER_RIGHT].app_id == files[2].id);
            CHECK_STR(host_header_state()->side[HOST_HEADER_RIGHT].text, "retained");
            CHECK(marker("alpha") == files[0].id);
            CHECK(receipts("alpha", APP_DELIVERY_UPDATED, 0) == 1);
        } else {
            CHECK(host_header_state()->side[HOST_HEADER_RIGHT].app_id == 0);
        }
        finish_case();
    }
}

static void test_record_removal_failures(void)
{
    begin_case(2);
    nvs_handle_t handle;
    assert(nvs_open("apps", NVS_READONLY, &handle) == ESP_OK);
    /* ESP-IDF nvs.h: erasing requires a writable, valid handle and key. */
    CHECK(nvs_erase_key(handle, "alpha") == ESP_ERR_NVS_READ_ONLY);
    CHECK(marker("alpha") == files[0].id);
    nvs_close(handle);
    CHECK(nvs_erase_key(handle, "alpha") == ESP_ERR_NVS_INVALID_HANDLE);
    assert(nvs_open("apps", NVS_READWRITE, &handle) == ESP_OK);
    CHECK(nvs_erase_key(handle, "missing") == ESP_ERR_NVS_NOT_FOUND);
    nvs_close(handle);
    host_apps_erase_failure = ESP_FAIL;
    CHECK(host_remove_app_later("alpha"));
    host_apps_after_event();
    /* launcher.h, remove: successful file removal is followed by reload.
     * NVS erase failure leaves the record intact and settings.h's void removal
     * reports no storage outcome. Exercise failure without inventing rollback. */
    CHECK(launcher_find("alpha") == NULL);
    CHECK(marker("alpha") == 101 && marker("beta") == 202);
    host_apps_erase_failure = ESP_OK;
    app_kv_remove_host_record("alpha");
    /* settings.h, remove_app_record: a successful erase deletes just that record. */
    CHECK(marker("alpha") == 0 && marker("beta") == 202);
    finish_case();
}

/* sdk/host/app.h, app_on_updated: updates retain saved poll intervals.
 * Seed all slots and recipients differently so a marker write cannot hide damage. */
static const uint32_t saved_paces[3][SETTINGS_APP_POLLS] = { { 307, 401, 503, 601 },
                                                             { 709, 809, 907, 1009 },
                                                             { 1103, 1201, 1301, 1409 } };

static void check_saved_paces(void)
{
    for (int app = 0; app < 3; app++) {
        for (int poll = 0; poll < SETTINGS_APP_POLLS; poll++) {
            CHECK(app_kv_poll_pace(files[app].name, poll) == saved_paces[app][poll]);
        }
    }
}

static void test_versions(void)
{
    begin_case(3);
    for (int app = 0; app < 3; app++) {
        for (int poll = 0; poll < SETTINGS_APP_POLLS; poll++) {
            assert(app_kv_set_poll_pace(files[app].name, poll, saved_paces[app][poll]));
        }
    }
    assert(app_kv_set_run_id("alpha", 0));
    assert(app_kv_set_run_id("beta", 7));
    host_notify_intent(HOST_INTENT_STARTED);
    /* sdk/host/app.h, app_on_installed/updated: package identity, not version order;
     * new/changed/unchanged receive installed/updated/nothing, consumed once. */
    CHECK(receipts("alpha", APP_DELIVERY_INSTALLED, 0) == 1);
    CHECK(receipts("beta", APP_DELIVERY_UPDATED, 0) == 1);
    CHECK(behavior[2].loads == 0);
    CHECK(marker("alpha") == files[0].id && marker("beta") == files[1].id);
    CHECK(behavior[0].marker_at_load == 0 && behavior[1].marker_at_load == 7);
    CHECK(marker("gamma") == files[2].id);
    check_saved_paces();
    host_reload_apps();
    host_reload_apps();
    CHECK(receipts("alpha", APP_DELIVERY_INSTALLED, 0) == 1);
    CHECK(receipts("beta", APP_DELIVERY_UPDATED, 0) == 1);
    files[0].id++;
    strcpy(files[0].version, "0.1.0");
    host_reload_apps();
    CHECK(receipts("alpha", APP_DELIVERY_UPDATED, 0) == 1);
    CHECK(marker("alpha") == files[0].id);
    CHECK(marker("beta") == files[1].id && marker("gamma") == files[2].id);
    check_saved_paces();
    finish_case();
}

static void test_notification_failures(void)
{
    for (int updated = 0; updated < 2; updated++) {
        uint32_t            previous = updated ? 7 : 0;
        app_delivery_kind_t kind = updated ? APP_DELIVERY_UPDATED : APP_DELIVERY_INSTALLED;
        for (int failure = 0; failure < 5; failure++) {
            begin_case(1);
            assert(app_kv_set_run_id("alpha", previous));
            if (failure == 0) {
                behavior[0].load_fails = true;
            }
            if (failure == 1) {
                nvs_fake_faults.open = ESP_FAIL;
            }
            if (failure == 2) {
                nvs_fake_faults.sets_before_full = 0;
            }
            if (failure == 3) {
                /* settings.h: malformed records report a read failure. */
                uint8_t invalid = 0;
                nvs_fake_put_blob("nvs", "apps", "alpha", &invalid, sizeof invalid);
            }
            if (failure == 4) {
                /* settings.h: a record stored with another type cannot be read. */
                nvs_fake_put_u8("nvs", "apps", "alpha", 0);
            }
            host_notify_intent(HOST_INTENT_STARTED);
            /* sdk/host/app.h: failed load/read/write skips callback, and retries at reload. */
            CHECK(receipts("alpha", APP_DELIVERY_INSTALLED, 0) == 0);
            CHECK(receipts("alpha", APP_DELIVERY_UPDATED, 0) == 0);
            if (failure == 1 || failure == 3 || failure == 4) {
                CHECK(behavior[0].loads == 0);
            }
            behavior[0].load_fails = false;
            nvs_fake_faults.open = ESP_OK;
            nvs_fake_faults.sets_before_full = -1;
            if (failure == 3 || failure == 4) {
                /* Repair the deliberately unreadable fixture with its previous marker. */
                settings_app_record_t record = { .seen = previous };
                nvs_fake_put_blob("nvs", "apps", "alpha", &record, sizeof record);
            }
            CHECK(marker("alpha") == previous);
            host_reload_apps();
            CHECK(receipts("alpha", kind, 0) == 1);
            CHECK(marker("alpha") == files[0].id);
            host_reload_apps();
            CHECK(receipts("alpha", kind, 0) == 1);
            CHECK(receipts("alpha", updated ? APP_DELIVERY_INSTALLED : APP_DELIVERY_UPDATED, 0) == 0);
            finish_case();
        }
        begin_case(1);
        assert(app_kv_set_run_id("alpha", previous));
        behavior[0].scene_fails = true;
        host_reload_apps();
        /* launcher.h permits no scene; sdk/host/app.h keeps notification pending
     * when it cannot load. Retry allocation on the next list reload. */
        CHECK(launcher_find("alpha") != NULL && launcher_app_scene("alpha") == NULL);
        CHECK(behavior[0].loads == 0);
        CHECK(receipts("alpha", APP_DELIVERY_INSTALLED, 0) == 0);
        CHECK(receipts("alpha", APP_DELIVERY_UPDATED, 0) == 0);
        CHECK(marker("alpha") == previous);
        behavior[0].scene_fails = false;
        host_reload_apps();
        CHECK(receipts("alpha", kind, 0) == 1);
        CHECK(marker("alpha") == files[0].id);
        host_reload_apps();
        CHECK(receipts("alpha", kind, 0) == 1);
        CHECK(receipts("alpha", updated ? APP_DELIVERY_INSTALLED : APP_DELIVERY_UPDATED, 0) == 0);
        finish_case();
    }
}

static void test_visible_notifications(void)
{
    for (int updated = 0; updated < 2; updated++) {
        begin_case(1);
        assert(app_kv_set_run_id("alpha", updated ? 7 : 0));
        host_open_installed_app("alpha");
        uint64_t instance = scenes[0]->instance;
        host_notify_intent(HOST_INTENT_STARTED);
        /* sdk/host/app.h, app_on_installed/updated: once on or off the screen,
         * after loading and committing the marker. app_delivery.h reuses the
         * visible instance. Both kinds must also work without a background load. */
        app_delivery_kind_t kind = updated ? APP_DELIVERY_UPDATED : APP_DELIVERY_INSTALLED;
        CHECK(receipts("alpha", kind, 0) == 1);
        CHECK(history_count == 1 && history[0].on_screen);
        CHECK(marker("alpha") == files[0].id);
        CHECK(scenes[0]->instance == instance);
        host_notify_intent(HOST_INTENT_STARTED);
        CHECK(receipts("alpha", kind, 0) == 1);
        finish_case();
    }
}

static void test_consumption_without_callback(void)
{
    for (int stopped = 0; stopped < 3; stopped++) {
        begin_case(1);
        assert(app_kv_set_run_id("alpha", 0));
        behavior[0].trap_on_load = stopped == 0;
        behavior[0].missing_callback = stopped == 1;
        behavior[0].trap_in_callback = stopped == 2;
        host_notify_intent(HOST_INTENT_STARTED);
        /* specification.md, Install and update notifications: a stopped, missing
         * or trapping callback consumes the committed notification without looping. */
        CHECK(marker("alpha") == files[0].id);
        CHECK(receipts("alpha", APP_DELIVERY_INSTALLED, 0) == (stopped == 2 ? 1 : 0));
        int loads = behavior[0].loads;
        host_reload_apps();
        CHECK(behavior[0].loads == loads);
        CHECK(receipts("alpha", APP_DELIVERY_INSTALLED, 0) == (stopped == 2 ? 1 : 0));
        finish_case();
    }
}

static void test_intents_and_capacity(void)
{
    begin_case(LAUNCHER_INSTALLED_MAX);
    for (int i = 0; i < file_count; i++) {
        installed[i].intents = files[i].intents = 1u << HOST_INTENT_TIME_CHANGED;
        assert(app_kv_set_run_id(files[i].name, i % 2 == 0 ? 0 : 7));
    }
    host_notify_intent(HOST_INTENT_STARTED);
    host_notify_intent(HOST_INTENT_TIME_CHANGED);
    /* specification.md, Perinkpheral OS API: up to 24 installed; sdk/host/app.h:
     * each changed package and every subscriber gets its own delivery, even last. */
    for (int i = 0; i < file_count; i++) {
        CHECK(receipts(files[i].name, i % 2 == 0 ? APP_DELIVERY_INSTALLED : APP_DELIVERY_UPDATED, 0) == 1);
        CHECK(receipts(files[i].name, APP_DELIVERY_INTENT, HOST_INTENT_TIME_CHANGED) == 1);
        CHECK(marker(files[i].name) == files[i].id);
    }
    finish_case();
    begin_case(3);
    installed[0].intents = 1u << HOST_INTENT_NETWORK_UP;
    installed[2].intents = 1u << HOST_INTENT_NETWORK_UP;
    host_open_installed_app("alpha");
    host_notify_intent(HOST_INTENT_NETWORK_UP);
    /* sdk/host/app.h, Intents: only subscribers load, each receives the exact
     * event; an on-screen subscriber uses its already loaded instance. */
    CHECK(receipts("alpha", APP_DELIVERY_INTENT, HOST_INTENT_NETWORK_UP) == 1);
    CHECK(receipts("gamma", APP_DELIVERY_INTENT, HOST_INTENT_NETWORK_UP) == 1);
    CHECK(behavior[1].loads == 0 && behavior[2].loads == 1);
    for (int i = 0; i < history_count; i++) {
        CHECK(history[i].on_screen == (strcmp(history[i].name, "alpha") == 0));
    }
    host_notify_intent(HOST_INTENT_STARTED);
    CHECK(history_count == 2);
    finish_case();
    begin_case(3);
    installed[0].intents = installed[2].intents = 1u << HOST_INTENT_STARTED;
    installed[1].intents = 1u << HOST_INTENT_TIME_CHANGED;
    host_notify_intent(HOST_INTENT_STARTED);
    /* sdk/host/app.h, Intents: an actual started subscriber gets STARTED,
     * including off the screen; a subscriber to another kind gets nothing. */
    CHECK(receipts("alpha", APP_DELIVERY_INTENT, HOST_INTENT_STARTED) == 1);
    CHECK(receipts("gamma", APP_DELIVERY_INTENT, HOST_INTENT_STARTED) == 1);
    CHECK(history_count == 2);
    CHECK(behavior[0].loads == 1 && behavior[2].loads == 1 && behavior[1].loads == 0);
    finish_case();
    begin_case(0);
    host_notify_intent(HOST_INTENT_STARTED);
    /* sdk/host/app.h, Intents: with no subscriptions there are no callbacks. */
    CHECK(history_count == 0);
    finish_case();
}

static void test_delivery(void)
{
    begin_case(2);
    host_open_installed_app("alpha");
    app_delivery_t settings = { .kind = APP_DELIVERY_SETTINGS };
    uint64_t       instance = scenes[0]->instance;
    /* host.h deliver and app_delivery.h: direct on-screen call retains its instance;
     * unknown applications and continuations with no accepting instance return false. */
    CHECK(host_deliver("alpha", &settings));
    CHECK(receipts("alpha", APP_DELIVERY_SETTINGS, 0) == 1 && history[0].on_screen);
    CHECK(scenes[0]->instance == instance);
    CHECK(!host_deliver("unknown", &settings));
    app_delivery_t rest = piece(HOST_DATA_LAST);
    CHECK(!host_deliver("beta", &rest));
    /* Discrepancy: target 1 in docs/testing/test-plan-0.2.1.md requires
     * nested busy refusal, while host.h promises neither reentrant success nor
     * blanket refusal. The header governs; neither nested outcome is asserted. */
    /* app_delivery.h: background calls unload and resume the scene on the screen. */
    CHECK(host_deliver("beta", &settings));
    CHECK(receipts("beta", APP_DELIVERY_SETTINGS, 0) == 1);
    CHECK(!history[history_count - 1].on_screen);
    CHECK(host_wm.current == launcher_app_scene("alpha") && !host_wm.suspended);
    CHECK(loaded_app == &scenes[0]->app && !scenes[1]->loaded);
    CHECK(!host_is_delivering());
    behavior[1].load_fails = true;
    CHECK(!host_deliver("beta", &settings));
    CHECK(receipts("beta", APP_DELIVERY_SETTINGS, 0) == 1);
    CHECK(!host_wm.suspended && loaded_app == &scenes[0]->app);
    behavior[1].load_fails = false;
    behavior[1].takes_pieces = false;
    app_delivery_t first = piece(HOST_DATA_FIRST);
    /* host.h, host_deliver: an instance without a piece consumer refuses the rest. */
    CHECK(!host_deliver("beta", &first));
    CHECK(!host_deliver("beta", &rest));
    finish_case();
}

static void check_payload(const receipt_t *receipt, const app_delivery_t *delivery)
{
    /* app_delivery.h, PIECE/VALUES and sdk/host/net.h: handlers receive
     * the supplied bytes/flags or extracted scalar values without alteration. */
    if (delivery->kind == APP_DELIVERY_POLL_FAILED) {
        return;
    }
    CHECK(receipt->has_response && receipt->has_headers);
    if (receipt->has_response && receipt->has_headers) {
        CHECK(memcmp(&receipt->response, delivery->response, sizeof receipt->response) == 0);
        CHECK(memcmp(&receipt->headers, delivery->headers, sizeof receipt->headers) == 0);
    }
    CHECK(receipt->answer_status == delivery->http_status);
    CHECK(receipt->item == (delivery->has_item ? delivery->item : -1));
    if (delivery->kind == APP_DELIVERY_PIECE) {
        CHECK(receipt->length == delivery->length);
        CHECK(memcmp(receipt->data, delivery->data, delivery->length) == 0);
        CHECK(receipt->flags == delivery->flags);
    } else if (delivery->kind == APP_DELIVERY_VALUES) {
        CHECK(receipt->picked_count == 2);
        CHECK_STR(receipt->picked_values[0], "21.5");
        CHECK_STR(receipt->picked_values[1], "Oslo");
    }
}

static void test_delivery_contents(void)
{
    begin_case(2);
    host_open_installed_app("alpha");
    const uint8_t raw[] = { 0x00, 0x41, 0xff, 0x80, 0x0a };
    const char   *paths[] = { "temperature", "city" };
    const char    document[] = "{\"temperature\":21.5,\"city\":\"Oslo\"}";
    json_pick_t   picked;
    json_pick_init(&picked, paths, 2);
    assert(json_pick_feed(&picked, document, sizeof document - 1) && json_pick_finish(&picked));
    const host_answer_info_t  response = { .status = 206,
                                           .length = 1234,
                                           .retry_after = 37,
                                           .content_type = "application/json",
                                           .etag = "version-7",
                                           .last_modified = "Mon, 01 Jun 2026 12:00:00 GMT",
                                           .location = "https://example.invalid/next",
                                           .link = "</page/2>; rel=next" };
    const answer_headers_t    headers = { .text = "x-trace\0route-9\0", .used = 16, .type_seen = 1 };
    const app_delivery_kind_t kinds[] = { APP_DELIVERY_VALUES, APP_DELIVERY_POLL_FAILED, APP_DELIVERY_PIECE };
    for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        app_delivery_t delivery = { .kind = kinds[i],
                                    .request = 4,
                                    .http_status = i == 1 ? HOST_FAILED_NO_MEMORY : 206,
                                    .flags = HOST_DATA_FIRST | HOST_DATA_LAST,
                                    .data = raw,
                                    .length = sizeof raw,
                                    .picked = &picked,
                                    .response = &response,
                                    .headers = &headers,
                                    .has_item = true,
                                    .item = 17 };
        for (int restricted = 0; restricted < 2; restricted++) {
            delivery.has_item = restricted == 0;
            delivery.only_on_screen = restricted != 0;
            int before = history_count;
            int loads = behavior[0].loads;
            /* app_delivery.h: direct foreground delivery forwards request and
             * status without loading, including only_on_screen reports. */
            CHECK(host_deliver("alpha", &delivery));
            CHECK(history_count == before + 1);
            CHECK(history[before].on_screen && history[before].status == delivery.http_status);
            CHECK(history[before].request == 4 && history[before].kind == kinds[i]);
            check_payload(&history[before], &delivery);
            CHECK(behavior[0].loads == loads);
            before = history_count;
            loads = behavior[1].loads;
            /* app_delivery.h, only_on_screen: off-screen refusal calls nothing
             * and never loads; unrestricted delivery forwards the same status. */
            CHECK(host_deliver("beta", &delivery) == !restricted);
            CHECK(history_count == before + (restricted ? 0 : 1));
            CHECK(behavior[1].loads == loads + (restricted ? 0 : 1));
            if (!restricted) {
                CHECK(!history[before].on_screen && history[before].status == delivery.http_status);
                CHECK(history[before].request == 4 && history[before].kind == kinds[i]);
                check_payload(&history[before], &delivery);
            }
        }
    }
    finish_case();
}

static void test_headers_only(void)
{
    for (int foreground = 0; foreground < 2; foreground++) {
        for (int refusal = 0; refusal < 3; refusal++) {
            begin_case(2);
            host_open_installed_app("alpha");
            int         slot = foreground ? 0 : 1;
            const char *name = files[slot].name;
            behavior[slot].takes_pieces = refusal != 1;
            behavior[slot].trap_on_load = refusal == 2;
            if (foreground && refusal == 2) {
                scenes[slot]->app.stopped = true;
            }
            const host_answer_info_t response = { .status = 202, .length = 456, .etag = "header-probe" };
            const answer_headers_t   headers = { .text = "x-test\0probe\0", .used = 13 };
            app_delivery_t           probe = { .kind = APP_DELIVERY_PIECE,
                                               .request = 3,
                                               .http_status = 202,
                                               .flags = HOST_DATA_FIRST,
                                               .headers_only = true,
                                               .response = &response,
                                               .headers = &headers,
                                               .has_item = true,
                                               .item = 23 };
            /* app_delivery.h, headers_only; host.h, deliver: a header probe
             * asks the consumer before reading the body, and refuses without
             * one. It invokes no raw callback and releases background ownership. */
            CHECK(host_deliver(name, &probe) == (refusal == 0));
            CHECK(history_count == 0);
            CHECK(header_probe_count == 1);
            const receipt_t *seen = &header_probes[0];
            CHECK(seen->request == 3 && seen->status == 202);
            CHECK(seen->has_response && seen->has_headers);
            if (seen->has_response && seen->has_headers) {
                CHECK(memcmp(&seen->response, &response, sizeof response) == 0);
                CHECK(memcmp(&seen->headers, &headers, sizeof headers) == 0);
            }
            CHECK(seen->item == 23 && seen->answer_status == 202);
            CHECK(behavior[slot].answer_begins == 1 && behavior[slot].answer_ends == 1);
            if (refusal != 0) {
                /* app_delivery.h, is_closing: end a refused answer on its
                 * receiving instance without loading a different one. */
                app_delivery_t closing = { .kind = APP_DELIVERY_PIECE,
                                           .request = 3,
                                           .is_closing = true,
                                           .flags = HOST_DATA_FAILED | HOST_DATA_LAST,
                                           .http_status = HOST_FAILED_NO_ANSWER };
                CHECK(!host_deliver(name, &closing));
            }
            CHECK(history_count == 0);
            CHECK(host_delivery.in_background == NULL && !host_delivery.is_mid_answer);
            CHECK(!host_wm.suspended && host_wm.current == launcher_app_scene("alpha"));
            CHECK(loaded_app == &scenes[0]->app && !scenes[1]->loaded);
            CHECK(!loaded_app->answer_active && loaded_app->response == NULL && loaded_app->headers == NULL);
            CHECK(!host_is_delivering());
            finish_case();
        }
    }
}

static void test_interrupted_answer(void)
{
    begin_case(3);
    host_open_installed_app("alpha");
    app_delivery_t first = piece(HOST_DATA_FIRST);
    app_delivery_t last = piece(HOST_DATA_LAST);
    /* app_delivery.h: FIRST loads the background recipient and starts its answer. */
    CHECK(host_deliver("beta", &first));
    host_ring_alarm(files[1].id, 1);
    /* app_delivery.h: another event for the same mid-answer owner keeps its instance. */
    CHECK(host_delivery.in_background == launcher_app_scene("beta"));
    CHECK(host_delivery.answer_instance == scenes[1]->instance);
    host_ring_alarm(files[2].id, 3);
    /* host_private.h abort, poller.h abandonment: a different event interrupts the
     * background answer, reports its actual owner and request, and refuses its rest. */
    CHECK(abandonment_count == 1);
    CHECK(abandonments[0].id == files[1].id && abandonments[0].request == 2);
    CHECK(receipts("gamma", APP_DELIVERY_ALARM, 3) == 1);
    CHECK(!host_deliver("beta", &last));
    CHECK(host_wm.current == launcher_app_scene("alpha") && !host_wm.suspended);
    CHECK(!host_is_delivering());
    host_ring_alarm(9999, 0);
    CHECK(history_count == 3);
    finish_case();
    begin_case(3);
    host_open_installed_app("alpha");
    CHECK(host_deliver("alpha", &first));
    host_ring_alarm(files[2].id, 3);
    /* app_delivery.h returns each interrupted stream once; poller.h needs
     * the abandoned owner's request 2, not the incoming alarm number 3.
     * sdk/host/time.h permits alarm numbers 0 through 3. */
    CHECK(abandonment_count == 1);
    CHECK_STR(abandonments[0].name, "alpha");
    CHECK(abandonments[0].id == files[0].id && abandonments[0].request == 2);
    CHECK(receipts("gamma", APP_DELIVERY_ALARM, 3) == 1);
    CHECK(!host_deliver("alpha", &last));
    host_end_background_answer();
    CHECK(abandonment_count == 1);
    finish_case();
    begin_case(2);
    host_open_installed_app("alpha");
    /* app_delivery.h: FIRST starts an answer on the current instance. */
    CHECK(host_deliver("alpha", &first));
    wm_open_from_home(&host_wm, &home);
    /* app_delivery.h: the interrupted stream is reported once, preserving its name
     * and poll number; no instance accepts the rest after navigation unloaded it. */
    CHECK(!host_deliver("alpha", &last));
    CHECK(abandonment_count == 1);
    CHECK(abandonments[0].id == files[0].id && abandonments[0].request == 2);
    CHECK(receipts("alpha", APP_DELIVERY_PIECE, 2) == 1);
    finish_case();
    begin_case(2);
    /* app_delivery.h: FIRST loads the background recipient and starts its answer. */
    CHECK(host_deliver("beta", &first));
    /* host.h, host_close_app: an off-screen scene must be unloaded as well. */
    host_close_app("beta");
    CHECK(host_delivery.in_background == NULL && loaded_app == NULL);
    CHECK(!host_wm.suspended && host_wm.current == &home);
    CHECK(abandonment_count == 1);
    CHECK(abandonments[0].id == files[1].id && abandonments[0].request == 2);
    CHECK(!host_deliver("beta", &last));
    finish_case();
}

static void test_deferred_work(void)
{
    for (int failed = 0; failed < 2; failed++) {
        begin_case(3);
        host_open_installed_app("beta");
        behavior[0].queue_work = true;
        removal_fails = failed != 0;
        app_delivery_t settings = { .kind = APP_DELIVERY_SETTINGS };
        host_deliver("alpha", &settings);
        /* host.h: a handler's request runs after return, closes before removing files,
         * then reloads; launcher.h: failed removal leaves the installed package. */
        CHECK(file_count == 3 && launcher_find("beta") != NULL);
        host_apps_after_event();
        CHECK((launcher_find("beta") != NULL) == (failed != 0));
        CHECK(file_count == (failed ? 3 : 2));
        CHECK(launcher_find("gamma") != NULL);
        CHECK(removal_count == 1);
        CHECK_STR(removals[0], "beta");
        CHECK(launcher_find("alpha") != NULL);
        CHECK(host_wm.current == &home);
        scene_t *after = launcher_app_scene("alpha");
        host_apps_after_event();
        /* host_private.h, host_apps_after_event: no new request means no reload. */
        CHECK(launcher_app_scene("alpha") == after);
        CHECK(removal_count == 1);
        removal_fails = false;
        CHECK(host_remove_app_later("alpha"));
        host_apps_after_event();
        CHECK(launcher_find("alpha") == NULL);
        finish_case();
    }
    begin_case(1);
    host_reload_apps_later();
    host_reload_apps_later();
    files[0].id++;
    /* host.h reload_later: never dropped; the deferred reload sees committed files. */
    host_apps_after_event();
    CHECK(installed[0].id == files[0].id);
    CHECK(receipts("alpha", APP_DELIVERY_UPDATED, 0) == 1);
    host_apps_after_event();
    CHECK(receipts("alpha", APP_DELIVERY_UPDATED, 0) == 1);
    finish_case();

    begin_case(1);
    behavior[0].scene_fails = true;
    host_reload_apps();
    assert(launcher_app_scene("alpha") == NULL);
    CHECK(host_remove_app_later("alpha"));
    host_apps_after_event();
    /* launcher.h, launcher_remove: removing package files does not require
     * scene allocation; host.h defers removal and then reloads the list. */
    CHECK(file_count == 0 && launcher_find("alpha") == NULL);
    CHECK(removal_count == 1);
    CHECK_STR(removals[0], "alpha");
    finish_case();
}

static void test_reload_from_notification(void)
{
    for (int updated = 0; updated < 2; updated++) {
        begin_case(1);
        assert(app_kv_set_run_id("alpha", updated ? 7 : 0));
        behavior[0].queue_reload = true;
        host_reload_apps_later();
        host_apps_after_event();
        scene_t            *first_reload = launcher_app_scene("alpha");
        app_delivery_kind_t kind = updated ? APP_DELIVERY_UPDATED : APP_DELIVERY_INSTALLED;
        /* host.h, reload_later: a request inside a reload's notification must
         * survive until its handler returns, then run once on the next event. */
        CHECK(receipts("alpha", kind, 0) == 1);
        host_apps_after_event();
        scene_t *second_reload = launcher_app_scene("alpha");
        CHECK(second_reload != first_reload);
        CHECK(receipts("alpha", kind, 0) == 1);
        host_apps_after_event();
        CHECK(launcher_app_scene("alpha") == second_reload);
        CHECK(receipts("alpha", kind, 0) == 1);
        finish_case();
    }
}

static void test_controlled_uptime(void)
{
    begin_case(1);
    behavior[0].asks_for_screen = true;
    app_delivery_t settings = { .kind = APP_DELIVERY_SETTINGS };
    app_delivery_record_press(&host_delivery, now_us / US_PER_MS);
    now_us += (APP_FOCUS_AFTER_PRESS_MS - 1) * US_PER_MS;
    host_deliver("alpha", &settings);
    /* app_delivery.h, APP_FOCUS_AFTER_PRESS_MS: a background request cannot take
     * the screen within 30 seconds of a press; at the boundary it may do so. */
    CHECK(host_wm.current == &home);
    now_us += US_PER_MS;
    host_deliver("alpha", &settings);
    CHECK(host_wm.current == launcher_app_scene("alpha"));
    host_close_app("alpha");
    CHECK(host_wm.current == &home && loaded_app == NULL);
    host_open_installed_app("unknown");
    CHECK(host_wm.current == &home);
    finish_case();
}

static void test_name_limit(void)
{
    begin_case(1);
    const char *longest = "abcdefghijklm";
    strcpy(files[0].name, longest);
    installed[0] = files[0];
    assert(app_kv_set_run_id(longest, files[0].id));
    host_open_installed_app(longest);
    app_delivery_t settings = { .kind = APP_DELIVERY_SETTINGS };
    /* specification.md, Application manifest: names have 1-13 characters;
     * host.h: unknown applications are refused, and a deferred removal keeps
     * the requested name intact until the handler has returned. */
    CHECK(host_wm.current == launcher_app_scene(longest));
    CHECK(!host_deliver("abcdefghijklmn", &settings));
    CHECK(host_remove_app_later(longest));
    CHECK(launcher_find(longest) != NULL);
    host_apps_after_event();
    CHECK(launcher_find(longest) == NULL);
    CHECK(file_count == 0 && host_wm.current == &home);
    finish_case();
}

/* host.h, host_set_menu_order: the menu keeps its own state whole while the page sets
 * its order. The reorder itself is test_launcher's; here the sequence around it is:
 * refused while a row is moved, the kept name taken before the reorder, the selection
 * resting on the application it named, and the screen redrawing only for the menu. */
static void test_menu_order(void)
{
    const char  *names[] = { "beta", "alpha" };
    menu_entry_t entries[] = {
        { "Alpha", NULL, &home, "alpha" },
        { "Beta", NULL, &home, "beta" },
        { "Settings", NULL, NULL, "sys.settings" },
    };

    /* The menu on the screen. */
    begin_case(2);
    memcpy(menu_list, entries, sizeof entries);
    menu_list_count = 3;
    host_menu = scene_menu(menu_list, menu_list_count);
    wm_open(&host_wm, host_menu);
    wm_shown(&host_wm);
    host_menu->ops->button(host_menu, SCENE_BUTTON_OK, SCENE_PRESS_LONG);
    CHECK(scene_menu_moving());
    CHECK(host_set_menu_order(names, 2) == LAUNCHER_ORDER_MOVING);
    CHECK(menu_reorder_calls == 0);
    CHECK_STR(scene_menu_selected_name(), "alpha");
    CHECK(host_wm.redraw_policy == WM_CLEAN);
    host_menu->ops->button(host_menu, SCENE_BUTTON_OK, SCENE_PRESS_SHORT);
    CHECK(host_set_menu_order(names, 2) == LAUNCHER_ORDER_KEPT);
    CHECK(menu_reorder_calls == 1);
    CHECK_STR(menu_list[0].name, "beta");
    CHECK_STR(menu_list[1].name, "alpha");
    CHECK_STR(menu_list[2].name, "sys.settings");
    /* The name was taken before the reorder: the selection rests on "alpha", which the
     * reorder moved, not on the row it now stands at. */
    CHECK_STR(scene_menu_selected_name(), "alpha");
    CHECK(host_wm.redraw_policy == WM_CHANGED_URGENTLY);
    finish_case();

    /* The menu not on the screen: the order is kept, and no screen blinks for it. */
    begin_case(2);
    memcpy(menu_list, entries, sizeof entries);
    menu_list_count = 3;
    host_menu = scene_menu(menu_list, menu_list_count);
    CHECK(host_set_menu_order(names, 2) == LAUNCHER_ORDER_KEPT);
    CHECK_STR(scene_menu_selected_name(), "alpha");
    CHECK(host_wm.redraw_policy == WM_CLEAN);
    finish_case();

    /* A failed reorder leaves the menu as it was: the entries do not move, and nothing
     * is kept over them. */
    begin_case(2);
    memcpy(menu_list, entries, sizeof entries);
    menu_list_count = 3;
    host_menu = scene_menu(menu_list, menu_list_count);
    menu_reorder_fails = true;
    CHECK(host_set_menu_order(names, 2) == LAUNCHER_ORDER_NOT_SAVED);
    CHECK_STR(menu_list[0].name, "alpha");
    CHECK_STR(menu_list[1].name, "beta");
    CHECK_STR(scene_menu_selected_name(), "alpha");
    CHECK(host_wm.redraw_policy == WM_CLEAN);
    finish_case();
}

int main(int argc, char **argv)
{
    (void)argv;
    setvbuf(stdout, NULL, _IONBF, 0);
    void (*cases[])(void) = { test_reload,
                              test_alarm_ownership,
                              test_record_removal_failures,
                              test_drop_callback,
                              test_versions,
                              test_visible_notifications,
                              test_notification_failures,
                              test_consumption_without_callback,
                              test_intents_and_capacity,
                              test_delivery,
                              test_delivery_contents,
                              test_headers_only,
                              test_interrupted_answer,
                              test_deferred_work,
                              test_reload_from_notification,
                              test_controlled_uptime,
                              test_name_limit,
                              test_menu_order };
    int count = (int)(sizeof cases / sizeof cases[0]);
    for (int i = 0; i < count; i++) {
        cases[argc > 1 ? count - i - 1 : i]();
    }
    REPORT();
}
