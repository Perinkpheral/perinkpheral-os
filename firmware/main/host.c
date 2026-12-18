/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * The main event loop: input, deadlines, calls from other tasks and frames.
 */
#include <string.h>

#include "esp_attr.h"

#include "priorities.h"
#include "host.h"
#include "host_private.h"
#include "notifications.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"

#include "app_scene.h"
#include "app_manifest.h"
#include "app_delivery.h"
#include "host_api.h"
#include "deadlines.h"
#include "app_host.h"
#include "gfx.h"
#include "gfx_icons.h"
#include "display.h"
#include "events.h"
#include "launcher.h"
#include "memory.h"
#include "poller.h"
#include "reset.h"
#include "power.h"
#include "scenes.h"
#include "screens.h"
#include "settings.h"
#include "app_update.h"
#include "app_code.h"
#include "storage.h"
#include "status.h"
#include "header.h"
#include "timers.h"
#include "wifi.h"
#include "wm.h"
#include "back_switch.h"
#include "question_press.h"
#include "words.h"
#include "units.h"

static const char *TAG = "host";

/* Delay before a frame the panel refused is offered again: the panel has just timed out. */
#define RETRY_FAILED_SHOW_MS (30 * 1000)

#define NOTHING_TO_SHOW UINT32_MAX

/* Events handled in a row before the pending frame is shown. */
#define EVENTS_BEFORE_SHOWING 24

/* Back buffer: frames are composed here and handed to the display service whole. */
static uint8_t s_frame[DISPLAY_FRAME_SIZE];

static void draw_header(gfx_t *surface, const scene_t *scene, void *context)
{
    (void)context;
    status_t status;
    status_read(&status);
    header_now_t now = {
        .network_ok = status.wifi_connected,
        .signal_bars = status.signal_bars,
        .time_known = status.date_known,
        .shows_clock = status.shows_clock,
        .local = status.local,
        .scene_left = scene->header_left,
        .scene_right = scene->header_right,
    };
    char             when[HEADER_WHEN_MAX + 1];
    screens_header_t header = header_compose(host_header_state(), &now, when, sizeof when);
    screens_header(surface, &header);
}

static refresh_reason_t refresh_reason(wm_change_t change)
{
    switch (change) {
    case WM_CHANGED_BY_SWITCH:
        return REFRESH_FOR_SWITCH;
    case WM_CHANGED_BY_INPUT:
        return REFRESH_FOR_BUTTON;
    case WM_CHANGED_URGENTLY:
        return REFRESH_FOR_REQUEST;
    case WM_CHANGED_IN_A_ROW:
        return REFRESH_FOR_ROW;
    case WM_CHANGED_CLEANLY:
        return REFRESH_FOR_CLEAN;
    default:
        return REFRESH_FOR_DATA;
    }
}

/* Owned by the main event loop; other tasks reach them through events_call(). */
wm_t                 host_wm;
app_delivery_state_t host_delivery;

/* Ends a background delivery in progress. The rest of the answer is dropped; an
 * interrupted poll is rescheduled by the poller. */
void host_end_background_answer(void)
{
    app_abandoned_t abandoned;
    app_delivery_abort(&host_delivery, &host_wm, esp_timer_get_time() / US_PER_MS, &abandoned);
    if (abandoned.owner != NULL) {
        const char *app_name = launcher_app_name(abandoned.owner);
        if (app_name != NULL) {
            poller_answer_was_abandoned(app_name, abandoned.request);
        }
    }
}

/* Called before every scene switch: the instance in the application area must
 * be unloaded first. */
static void before_switch(void *context)
{
    (void)context;
    host_end_background_answer();
}

static question_press_t s_question_press;

const scene_t *host_scene_on_panel(void)
{
    return s_question_press.shown_scene;
}
#define BUTTON_BACK_INDEX 3

/* The buttons in the order they sit on the device. */
static const scene_button_t BUTTON_ROLE[] = {
    SCENE_BUTTON_UP,
    SCENE_BUTTON_OK,
    SCENE_BUTTON_DOWN,
    SCENE_BUTTON_BACK,
};

static void on_button(wm_t *wm, uint8_t index, event_press_t press, int64_t at_ms, bool long_held)
{
    static const scene_press_t SCENE_PRESS_OF[] = {
        [EVENT_PRESS_DOWN] = SCENE_PRESS_DOWN,
        [EVENT_PRESS_UP] = SCENE_PRESS_UP,
        [EVENT_PRESS_SHORT] = SCENE_PRESS_SHORT,
        [EVENT_PRESS_LONG] = SCENE_PRESS_LONG,
    };
    if (press == EVENT_PRESS_SHORT || press == EVENT_PRESS_LONG) {
        ESP_LOGI(TAG, "button %d %s", index + 1, press == EVENT_PRESS_LONG ? "long" : "short");
    }
    power_record_press();
    app_delivery_record_press(&host_delivery, at_ms); /* blocks screen_request() for a while */
    if (press == EVENT_PRESS_DOWN) {
        notifications_record_press();
    }
    /* The scene on the screen must be loaded to take the press. */
    host_end_background_answer();
    /* BACK held with UP or DOWN opens the neighbour in menu order; scenes never see the chord.
     * In the menu UP and DOWN select rows instead. */
    static back_switch_state_t s_back_switch;
    if (index == BUTTON_BACK_INDEX && press == EVENT_PRESS_UP && long_held) {
        /* The LONG event can be refused by a full queue; the reserved UP carries it. */
        back_switch_press(&s_back_switch, SCENE_BUTTON_BACK, SCENE_PRESS_LONG, wm->current != wm->home);
    }

    back_switch_t chord = back_switch_press(&s_back_switch, BUTTON_ROLE[index], SCENE_PRESS_OF[press],
                                            wm->current != wm->home);
    if (chord == BACK_SWITCH_PREVIOUS || chord == BACK_SWITCH_NEXT) {
        scene_t *neighbour = scene_menu_neighbour(wm->current, chord == BACK_SWITCH_NEXT ? 1 : -1);
        if (neighbour != NULL) {
            ESP_LOGI(TAG, "BACK with button %d: the %s application", index + 1,
                     chord == BACK_SWITCH_NEXT ? "next" : "previous");
            /* The application switched from keeps its session. A notice or a question
             * is not in the row and is closed. */
            if (scene_menu_lists(wm->current)) {
                wm_open_beside(wm, neighbour);
            } else {
                host_open_from_menu(neighbour);
            }
        }
        return;
    }
    if (chord == BACK_SWITCH_SWALLOW) {
        return;
    }
    if (chord == BACK_SWITCH_LONG_BACK) {
        press = EVENT_PRESS_LONG; /* held past the long-press time and released without a chord */
    }
    /* Long BACK always reaches the window manager, even over a question. */
    bool is_home_press = index == BUTTON_BACK_INDEX && press == EVENT_PRESS_LONG;
    if (!is_home_press && !question_press_accepts(&s_question_press, wm->current, BUTTON_ROLE[index],
                                                  SCENE_PRESS_OF[press], at_ms)) {
        return;
    }
    notifications_record_going_home(is_home_press);
    wm_button(wm, BUTTON_ROLE[index], SCENE_PRESS_OF[press]);
    notifications_record_going_home(false);
}

/* Frames shown since boot (X-Frame of /api/screen). */
static uint32_t s_frames_shown;

uint32_t host_frames_shown(void)
{
    return s_frames_shown;
}

bool host_frame_is_pending(void)
{
    return wm_pending_change(&host_wm) != WM_CLEAN;
}

void host_open_from_menu(scene_t *scene)
{
    wm_open_from_home(&host_wm, scene);
}

/* Refresh-policy waits longer than this are logged once per frame. */
#define LOGGED_WAIT_FROM_MS 2000
static bool    s_wait_logged;
static int64_t s_show_retry_at_ms;

/* Composes and offers the frame when it changed. Returns the wait before the next
 * offer, or NOTHING_TO_SHOW when the panel is up to date. */
static uint32_t show_pending_frame(wm_t *wm, gfx_t *screen)
{
    wm_change_t change = wm_pending_change(wm);
    /* During background delivery the scene is unloaded; its picture stays on the panel. */
    if (change == WM_CLEAN || wm->suspended) {
        return NOTHING_TO_SHOW;
    }
    int64_t retry_wait_ms = s_show_retry_at_ms - esp_timer_get_time() / US_PER_MS;
    if (retry_wait_ms > 0) {
        return (uint32_t)retry_wait_ms;
    }
    refresh_reason_t reason = refresh_reason(change);
    /* Not drawn while the refresh policy would refuse it. */
    uint32_t too_soon_ms = display_wait_ms(reason);
    if (too_soon_ms > 0) {
        if (!s_wait_logged && too_soon_ms > LOGGED_WAIT_FROM_MS) {
            s_wait_logged = true;
            ESP_LOGI(TAG, "a redraw waits %u s: the refresh policy", (unsigned)(too_soon_ms / 1000));
        }
        return too_soon_ms;
    }
    s_wait_logged = false;
    wm_draw(wm, screen);
    /* A refresh is mostly waiting for the panel: it runs at the idle speed. */
    power_work_end();
    display_result_t shown = display_show(s_frame, reason);
    power_work_begin();
    switch (shown) {
    case DISPLAY_DEFERRED:
        return display_wait_ms(reason);
    case DISPLAY_FAILED:
        ESP_LOGW(TAG, "the panel did not take the frame");
        s_show_retry_at_ms = esp_timer_get_time() / US_PER_MS + RETRY_FAILED_SHOW_MS;
        return RETRY_FAILED_SHOW_MS;
    case DISPLAY_SHOWN:
        s_frames_shown++;
        break;
    case DISPLAY_UNCHANGED:
        break;
    }
    s_show_retry_at_ms = 0;
    question_press_shown(&s_question_press, wm->current, esp_timer_get_time() / US_PER_MS);
    wm_shown(wm);
    return NOTHING_TO_SHOW;
}

/* Formats the applications partition and restarts. */
static void format_storage(void)
{
    storage_format();
    app_code_erase_all(); /* the code of applications that are no more */
    host_stop_soon(HOST_STOP_RESTART);
}

/* The default application's scene; NULL when none is set or it is not installed. */
static scene_t *default_scene(void)
{
    appconf_t settings;
    settings_read(&settings);
    return settings.default_app[0] != '\0' ? launcher_app_scene(settings.default_app) : NULL;
}

/* Application the development tools restart into: used by the next boot only. Kept in
 * RTC memory and validated by a mark. */
#define START_ONCE_MARK 0x52554E31u /* "RUN1" */
static RTC_NOINIT_ATTR struct {
    uint32_t mark;
    char     name[APP_NAME_MAX + 1];
} s_start_once;

void host_start_once(const char *app_name)
{
    strlcpy(s_start_once.name, app_name, sizeof s_start_once.name);
    s_start_once.mark = START_ONCE_MARK;
}

static scene_t *take_start_once(void)
{
    bool is_one = s_start_once.mark == START_ONCE_MARK;
    s_start_once.mark = 0;
    s_start_once.name[APP_NAME_MAX] = '\0';
    return is_one ? launcher_app_scene(s_start_once.name) : NULL;
}

/* The scene after the splash, in order: Wi-Fi setup (no network stored, Wi-Fi not off),
 * the development tools' application, the default application, the last application,
 * the menu. */
static scene_t *scene_with_storage(scene_t *menu)
{
    wifi_status_t wifi;
    wifi_get_status(&wifi);
    if (wifi.ssid[0] == '\0' && wifi.phase != WIFI_PHASE_OFF) {
        /* Without the setup application the menu is shown; About shows the address. */
        return launcher_setup() != NULL ? launcher_setup() : menu;
    }
    scene_t *chosen = take_start_once();
    if (chosen == NULL) {
        chosen = default_scene();
    }
    if (chosen != NULL) {
        return chosen;
    }
    char last_app[APP_NAME_MAX + 1];
    settings_load_last_app(last_app, sizeof last_app);
    scene_t *last_scene = launcher_app_scene(last_app);
    return last_scene != NULL ? last_scene : menu;
}

/* An unreadable applications partition asks the user first. */
static scene_t *scene_after_boot(scene_t *menu)
{
    scene_t *next = scene_with_storage(menu);
    return storage_is_mounted() ? next : scene_storage_error(next, format_storage);
}

/* The splash is About while it is loaded; a stopped About is not shown as the splash. */
static bool about_is_shown(scene_t *about)
{
    return app_scene_app(about) != NULL;
}

/* Remembers the application on the screen for the next boot. */
static void save_current_app(const wm_t *wm)
{
    const char *app_name = launcher_app_name(wm->current);
    if (app_name != NULL) {
        settings_save_last_app(app_name);
    }
}

static scene_t *s_menu;

void host_renew_menu(void)
{
    int           count;
    menu_entry_t *entries = launcher_entries(&count);
    scene_menu(entries, count);
    /* The splash target may have been one of the reloaded applications. */
    scene_boot_splash(scene_after_boot(s_menu), timers_set, launcher_about(), about_is_shown);
}

launcher_order_result_t host_set_menu_order(const char *const *names, int count)
{
    if (scene_menu_moving()) {
        return LAUNCHER_ORDER_MOVING;
    }
    const char             *kept = scene_menu_selected_name();
    launcher_order_result_t result = launcher_reorder_apps(names, count);
    if (result == LAUNCHER_ORDER_KEPT) {
        scene_menu_entries_changed(kept);
        /* An application on the screen must not blink for a menu it does not show. */
        if (host_wm.current == s_menu) {
            wm_invalidate(&host_wm, WM_CHANGED_URGENTLY);
        }
    }
    return result;
}

/* ---- stopping ----
 *
 * A restart unloads the application (app_on_terminate), holds the poller, sleeps the
 * panel and only then restarts. Each step is complete when its call returns. */

#define STOP_DELAY_MS 1000 /* lets the HTTP answer of the request leave first */

static host_stop_t s_stop_reason;

static void stop(host_stop_t why)
{
    static const char *const WHY[] = {
        [HOST_STOP_RESTART] = "restart",
        [HOST_STOP_FACTORY_RESET] = "factory reset",
    };
    ESP_LOGW(TAG, "stopping: %s", WHY[why]);
    /* Scene: app_on_blur(), app_on_terminate(). */
    wm_suspend(&host_wm);
    /* Background instance, if any. */
    if (host_delivery.in_background != NULL) {
        app_scene_end_background(host_delivery.in_background);
    }
    poller_hold(); /* never released */
    display_rest();
    if (why == HOST_STOP_FACTORY_RESET) {
        reset_mark_factory();
    }
    esp_restart();
}

void host_redraw(bool is_clean)
{
    wm_invalidate(&host_wm, is_clean ? WM_CHANGED_CLEANLY : WM_CHANGED_URGENTLY);
}

void host_stop_soon(host_stop_t why)
{
    /* Any task may call this. A pending factory reset is never downgraded to a restart. */
    host_stop_t was = __atomic_load_n(&s_stop_reason, __ATOMIC_SEQ_CST);
    while (
        was != HOST_STOP_FACTORY_RESET &&
        !__atomic_compare_exchange_n(&s_stop_reason, &was, why, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
    }
    if (!deadlines_set_in(DEADLINE_STOP, 0, 0, STOP_DELAY_MS)) {
        esp_restart(); /* no deadline slot: restart without the orderly stop */
    }
}

/* ---- deadlines ---- */

/* One pending EVENT_DEADLINES covers every due deadline. */
static volatile bool s_deadline_event_pending;

/* From the timer's task. */
static bool post_deadlines_event(void)
{
    if (s_deadline_event_pending) {
        return true;
    }
    /* Set before posting: the main event loop may handle the event at once. */
    s_deadline_event_pending = true;
    event_t event = { .kind = EVENT_DEADLINES };
    if (!events_post(&event)) {
        s_deadline_event_pending = false;
    }
    return s_deadline_event_pending;
}

void host_deadlines_start(void)
{
    host_notices_start();
    deadlines_start(post_deadlines_event);
}

/* Due deadlines handled per event; the rest wait behind queued input. */
#define DEADLINES_IN_A_ROW 8

static void on_menu_idle_timeout(void);

static void answer_deadlines(void)
{
    s_deadline_event_pending = false;
    deadline_id_t due;
    for (int answered = 0; answered < DEADLINES_IN_A_ROW; answered++) {
        if (!deadlines_take_due(&due)) {
            return;
        }
        switch ((deadline_kind_t)due.kind) {
        case DEADLINE_SCENE_TIMER:
            wm_timer(&host_wm, due.number);
            break;
        case DEADLINE_ALARM:
            host_ring_alarm(due.owner, due.number);
            break;
        case DEADLINE_AWAKE_WINDOW:
            power_awake_period_ended();
            break;
        case DEADLINE_MEMORY_CHECK:
            memory_check();
            break;
        case DEADLINE_POWER_CHECK:
            if (power_check()) {
                poller_reschedule(); /* the power profile changed the minimum interval */
            }
            break;
        case DEADLINE_WIFI_RESCUE:
            wifi_rescue_is_due();
            break;
        case DEADLINE_WIFI_RETRY:
            wifi_retry_is_due();
            break;
        case DEADLINE_DATE:
            status_check();
            break;
        case DEADLINE_PANEL_SLEEP:
            display_rest();
            break;
        case DEADLINE_PANEL_KEEPALIVE:
            power_work_end();
            display_keepalive();
            power_work_begin();
            break;
        case DEADLINE_POLL:
            poller_poll_is_due(due.owner, due.number);
            break;
        case DEADLINE_POLLER_CHECK:
            poller_check();
            break;
        case DEADLINE_CONFIRM:
            host_confirm_timed_out();
            break;
        case DEADLINE_MENU_IDLE:
            on_menu_idle_timeout();
            break;
        case DEADLINE_APP_UPDATE:
            app_update_is_due();
            break;
        case DEADLINE_NOTICE:
            notifications_time_out();
            break;
        case DEADLINE_STOP:
            stop(s_stop_reason);
            break;
        }
    }
    deadlines_reschedule();
}

/* After menu_idle_min in the menu without a press the default application opens.
 * Only the menu times out; applications stay until closed. */
static bool s_menu_is_watched;

static void update_menu_idle_timer(bool was_touched)
{
    scene_t *chosen = default_scene();
    scene_menu_set_back_target(chosen);
    if (host_wm.current != s_menu || chosen == NULL) {
        if (s_menu_is_watched) {
            deadlines_cancel(DEADLINE_MENU_IDLE, 0, 0);
            s_menu_is_watched = false;
        }
        return;
    }
    if (!s_menu_is_watched || was_touched) {
        appconf_t settings;
        settings_read(&settings);
        s_menu_is_watched = deadlines_set_in(DEADLINE_MENU_IDLE, 0, 0,
                                             (int64_t)settings.menu_idle_min * MS_PER_MINUTE);
    }
}

static void on_menu_idle_timeout(void)
{
    s_menu_is_watched = false;
    scene_t *chosen = default_scene();
    if (host_wm.current == s_menu && chosen != NULL) {
        wm_open_from_home(&host_wm, chosen);
    }
}

/* Applies the display settings. Font and language redraw cleanly, dithering redraws; other
 * settings leave the panel alone. Applications take a new language on their next load;
 * the application list is reloaded for the menu titles. */
static void follow_settings(const appconf_t *before, const appconf_t *now)
{
    bool font_changed = before->font != now->font;
    bool language_changed = strcmp(before->language, now->language) != 0;
    if (font_changed) {
        gfx_font_use((gfx_family_t)now->font);
    }
    if (language_changed) {
        words_use(now->language);
        host_reload_apps_later();
    }
    if (font_changed || language_changed) {
        host_redraw(true);
    } else if (before->dither != now->dither) {
        host_redraw(false);
    }
}

void host_run(void)
{
    settings_watch(follow_settings);
    /* The main task starts at priority 1; a refresh meeting a TLS handshake then took 2.7 s. */
    vTaskPrioritySet(NULL, PRIORITY_HOST_LOOP);
    launcher_start();
    int           menu_entry_count;
    menu_entry_t *menu_entries = launcher_entries(&menu_entry_count);
    scene_t      *menu = scene_menu(menu_entries, menu_entry_count);
    scene_menu_set_on_order(launcher_save_order);
    s_menu = menu;

    gfx_t screen;
    gfx_init(&screen, s_frame, DISPLAY_WIDTH, DISPLAY_HEIGHT);

    /* The splash is About; without it the device starts at the splash target. */
    scene_t *after_boot = scene_after_boot(menu);
    bool     shows_splash = launcher_about() != NULL;
    scene_t *first = shows_splash
                         ? scene_boot_splash(after_boot, timers_set, launcher_about(), about_is_shown)
                         : after_boot;
    wm_init(&host_wm, menu, first, draw_header, NULL);
    /* Intent "started" for subscribed applications. */
    app_host_notify_started();

    app_delivery_init(&host_delivery);
    wm_before_switch(&host_wm, before_switch, NULL);
    events_set_host_loop_task();
    poller_start();
    power_work_begin();

    int events_since_shown = 0;
    for (;;) {
        /* Queued events go before a refresh, up to EVENTS_BEFORE_SHOWING in a row. */
        uint32_t wait_ms = 0;
        if (!events_are_waiting() || events_since_shown >= EVENTS_BEFORE_SHOWING) {
            wait_ms = show_pending_frame(&host_wm, &screen);
            events_since_shown = 0;
            events_report_dropped();
        }
        events_since_shown++;

        event_t event;
        power_work_end();
        bool has_event = events_wait(&event, wait_ms);
        power_work_begin();
        if (!has_event) {
            continue;
        }
        const scene_t *scene_before = host_wm.current;
        switch (event.kind) {
        case EVENT_BUTTON:
            on_button(&host_wm, event.button.index, event.button.press, event.button.at_ms,
                      event.button.long_held);
            break;
        case EVENT_DEADLINES:
            answer_deadlines();
            break;
        case EVENT_STATUS_CHANGED:
            wm_invalidate(&host_wm, WM_CHANGED_BY_DATA);
            break;
        case EVENT_STATUS_SET:
            wm_invalidate(&host_wm, WM_CHANGED_URGENTLY);
            break;
        case EVENT_CALL:
            events_answer_call(event.call);
            break;
        case EVENT_INTENT:
            host_notify_intent(event.intent);
            break;
        }
        host_notices_after_event();
        host_apps_after_event();
        if (host_wm.current != scene_before) {
            save_current_app(&host_wm);
        }
        update_menu_idle_timer(event.kind == EVENT_BUTTON || host_wm.current != scene_before);
    }
}
