/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "tinytest.h"

#include <setjmp.h>
#include <stdlib.h>

#include "../../main/power.c"

/* docs/specification.md, Power and profiles: two minutes and five seconds. These
 * expectations deliberately do not use the implementation's timing constants. */
enum { AWAKE_MS = 120000, CABLE_MS = 5000, FAKE_HANDLES = 4, CALLBACKS_MAX = 64 };
/* A bounded registry is a fake resource limit, not a promised product capacity. */
enum { FAKE_WATCHERS_MAX = 6 };

struct power_fake_mutex {
    bool live;
    int  owner;
};

struct esp_pm_lock {
    bool               live;
    esp_pm_lock_type_t type;
    int                arg;
    const char        *name;
    unsigned           depth;
};

static struct {
    int64_t                              now_ms;
    deadline_table_t                     deadlines;
    struct power_fake_mutex              mutexes[FAKE_HANDLES];
    struct esp_pm_lock                   pm_locks[FAKE_HANDLES];
    int                                  task;
    bool                                 competing_release;
    bool                                 interleave_release;
    int                                  holds_before_contention;
    bool                                 saving_before_contention;
    unsigned                             contentions;
    bool                                 fail_mutex_create;
    int                                  fail_pm_create; /* lock creations still to fail */
    bool                                 fail_pm_configure;
    bool                                 mutex_failed;
    bool                                 pm_create_failed;
    bool                                 pm_configure_failed;
    bool                                 deadline_failed;
    esp_pm_config_t                      pm;
    bool                                 pm_configured;
    unsigned                             invalid_arguments;
    settings_watch_fn                    watchers[FAKE_WATCHERS_MAX];
    size_t                               watcher_count;
    bool                                 radio_on;
    bool                                 host_connected;
    bool                                 enumeration_ready;
    bool                                 enumerated;
    bool                                 bus_clock;
    bool                                 pads;
    bool                                 pull_override;
    usb_serial_jtag_pull_override_vals_t pulls;
    bool                                 rcc_owned;
    bool                                 console_dropped;
    bool                                 delayed_attached;
    uint64_t                             off_bus_ms;
    TickType_t                           delay_ticks;
    bool                                 reachable[CALLBACKS_MAX];
    size_t                               reachable_count;
} fake;

static jmp_buf expected_assert;
static bool    expecting_assert;

void power_fake_assert(int condition, const char *expression)
{
    if (condition) {
        return;
    }
    if (expecting_assert) {
        longjmp(expected_assert, 1);
    }
    /* ESP-IDF/FreeRTOS header contracts: invalid handles and mutex misuse must
     * never silently succeed. A deadlock is reported here without a real wait. */
    fprintf(stderr, "invalid fake API use: %s\n", expression);
    CHECK(condition);
    exit(EXIT_FAILURE);
}

const char *esp_err_to_name(esp_err_t error)
{
    return error == ESP_OK ? "ESP_OK" : "error";
}

static bool valid_frequency(int mhz)
{
    /* ESP32-C6, 40 MHz crystal: rtc_clk_cpu_freq_mhz_to_config accepts crystal
     * dividers or 80/120/160 MHz. pm_impl.c requires at least 2 MHz. */
    if (mhz >= 2 && mhz <= 40) {
        int divider = 40 / mhz;
        return (40 + divider / 2) / divider == mhz;
    }
    return mhz == 80 || mhz == 120 || mhz == 160;
}

esp_err_t esp_pm_configure(const void *config)
{
    const esp_pm_config_t *wanted = config;
    if (wanted == NULL || !valid_frequency(wanted->min_freq_mhz) || !valid_frequency(wanted->max_freq_mhz) ||
        wanted->min_freq_mhz > wanted->max_freq_mhz) {
        fake.invalid_arguments++;
        return ESP_ERR_INVALID_ARG;
    }
    if (fake.fail_pm_configure) {
        fake.fail_pm_configure = false;
        fake.pm_configure_failed = true;
        return ESP_ERR_NOT_SUPPORTED;
    }
    fake.pm = *wanted;
    fake.pm_configured = true;
    return ESP_OK;
}

esp_err_t esp_pm_lock_create(esp_pm_lock_type_t type, int arg, const char *name, esp_pm_lock_handle_t *out)
{
    if (out == NULL) {
        fake.invalid_arguments++;
        return ESP_ERR_INVALID_ARG;
    }
    /* ESP-IDF esp_pm.h: invalid lock types abort; NULL names are valid. */
    configASSERT(type >= ESP_PM_CPU_FREQ_MAX && type < ESP_PM_LOCK_MAX);
    if (fake.fail_pm_create > 0) {
        fake.fail_pm_create--;
        fake.pm_create_failed = true;
        return ESP_ERR_NO_MEM;
    }
    for (size_t i = 0; i < FAKE_HANDLES; i++) {
        if (!fake.pm_locks[i].live) {
            fake.pm_locks[i] = (struct esp_pm_lock){ .live = true, .type = type, .arg = arg, .name = name };
            *out = &fake.pm_locks[i];
            return ESP_OK;
        }
    }
    return ESP_ERR_NO_MEM;
}

static bool valid_pm_lock(esp_pm_lock_handle_t lock)
{
    for (size_t i = 0; i < FAKE_HANDLES; i++) {
        if (lock == &fake.pm_locks[i] && fake.pm_locks[i].live) {
            return true;
        }
    }
    return false;
}

esp_err_t esp_pm_lock_acquire(esp_pm_lock_handle_t lock)
{
    if (!valid_pm_lock(lock)) {
        fake.invalid_arguments++;
        return ESP_ERR_INVALID_ARG;
    }
    lock->depth++;
    return ESP_OK;
}

esp_err_t esp_pm_lock_release(esp_pm_lock_handle_t lock)
{
    if (!valid_pm_lock(lock)) {
        fake.invalid_arguments++;
        return ESP_ERR_INVALID_ARG;
    }
    if (lock->depth == 0) {
        fake.invalid_arguments++;
        return ESP_ERR_INVALID_STATE;
    }
    lock->depth--;
    return ESP_OK;
}

SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    if (fake.fail_mutex_create) {
        fake.fail_mutex_create = false;
        fake.mutex_failed = true;
        return NULL;
    }
    for (size_t i = 0; i < FAKE_HANDLES; i++) {
        if (!fake.mutexes[i].live) {
            fake.mutexes[i].live = true;
            return &fake.mutexes[i];
        }
    }
    return NULL;
}

static bool valid_mutex(SemaphoreHandle_t mutex)
{
    for (size_t i = 0; i < FAKE_HANDLES; i++) {
        if (mutex == &fake.mutexes[i] && fake.mutexes[i].live) {
            return true;
        }
    }
    return false;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t mutex, TickType_t wait)
{
    configASSERT(valid_mutex(mutex));
    if (mutex->owner != 0) {
        /* FreeRTOS semphr.h: zero wait refuses contention; an infinite wait
         * resumes only after the other owner gives. Model that owner running
         * deterministically, with no host thread, sleep or target-code hook. */
        if (wait != portMAX_DELAY) {
            return pdFALSE;
        }
        configASSERT(mutex->owner != fake.task && fake.competing_release);
        /* specification.md, Ownership and invariants: the waiter cannot
         * change protected state before the current owner releases the mutex. */
        CHECK(s_radio_holds == fake.holds_before_contention);
        CHECK(power_is_saving() == fake.saving_before_contention);
        int waiter = fake.task;
        fake.task = mutex->owner;
        configASSERT(xSemaphoreGive(mutex) == pdTRUE);
        if (fake.interleave_release) {
            fake.interleave_release = false;
            power_release_radio();
            /* power.h, counted holds: the owner's matching last release turns
             * the radio off while the waiting hold has not acquired ownership. */
            CHECK(!fake.radio_on);
        }
        fake.task = waiter;
        fake.competing_release = false;
        fake.contentions++;
    }
    mutex->owner = fake.task;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t mutex)
{
    configASSERT(valid_mutex(mutex));
    if (mutex->owner == 0) {
        return pdFALSE;
    }
    configASSERT(mutex->owner == fake.task);
    mutex->owner = 0;
    return pdTRUE;
}

bool deadlines_set_in(deadline_kind_t kind, uint32_t owner, int number, int64_t in_ms)
{
    bool stored = deadline_table_set(&fake.deadlines, (deadline_id_t){ kind, owner, number },
                                     fake.now_ms + in_ms, true);
    fake.deadline_failed |= !stored;
    return stored;
}

void deadlines_cancel(deadline_kind_t kind, uint32_t owner, int number)
{
    deadline_table_cancel(&fake.deadlines, (deadline_id_t){ kind, owner, number });
}

void settings_watch(settings_watch_fn watcher)
{
    configASSERT(watcher != NULL);
    configASSERT(fake.watcher_count < FAKE_WATCHERS_MAX);
    fake.watchers[fake.watcher_count++] = watcher;
}

static void settings_changed(const appconf_t *before, const appconf_t *now)
{
    /* settings.h: notify every watcher in registration order. */
    for (size_t i = 0; i < fake.watcher_count; i++) {
        fake.watchers[i](before, now);
    }
}

void wifi_set_radio(bool on)
{
    /* wifi.h: this models an installed network with no setup AP, where off is
     * honored. The void API has no injectable error result. */
    /* apply_radio reads service state and requires its mutex (power.c).
     * A failed take must not permit any resulting radio state to escape. */
    configASSERT(valid_mutex(s_lock) && s_lock->owner == fake.task);
    fake.radio_on = on;
}

static bool usb_attached(void)
{
    /* USB full-speed idle: D+ up, D- down. A D- pull-up is an invalid
     * full-speed attachment, not a disconnected bus (HAL pull controls). */
    return fake.bus_clock && fake.pads &&
           (!fake.pull_override || (fake.pulls.dp_pu && !fake.pulls.dp_pd && !fake.pulls.dm_pu));
}

static bool usb_detached(void)
{
    return !fake.bus_clock || !fake.pads || (fake.pull_override && !fake.pulls.dp_pu && !fake.pulls.dm_pu);
}

static void observe_console(void)
{
    fake.console_dropped |= fake.enumerated && !usb_attached();
    if (!usb_attached()) {
        fake.enumerated = false;
    }
    if (fake.host_connected && usb_attached() && fake.enumeration_ready) {
        fake.enumerated = true;
    }
}

bool usb_serial_jtag_is_connected(void)
{
    observe_console();
    return fake.host_connected && fake.enumerated && usb_attached();
}

int power_fake_rcc_enter(void)
{
    configASSERT(!fake.rcc_owned);
    fake.rcc_owned = true;
    return 1;
}

int power_fake_rcc_exit(void)
{
    configASSERT(fake.rcc_owned);
    fake.rcc_owned = false;
    return 0;
}

void usb_serial_jtag_ll_enable_bus_clock(bool enabled)
{
    configASSERT(fake.rcc_owned);
    fake.bus_clock = enabled;
    observe_console();
}

void usb_serial_jtag_ll_phy_enable_pad(bool enabled)
{
    fake.pads = enabled;
    observe_console();
}

void usb_serial_jtag_ll_phy_enable_pull_override(const usb_serial_jtag_pull_override_vals_t *values)
{
    configASSERT(values != NULL);
    fake.pulls = *values;
    fake.pull_override = true;
    observe_console();
}

void usb_serial_jtag_ll_phy_disable_pull_override(void)
{
    fake.pull_override = false;
    observe_console();
}

void vTaskDelay(TickType_t ticks)
{
    fake.delay_ticks = ticks;
    fake.delayed_attached |= usb_attached();
    if (usb_detached()) {
        fake.off_bus_ms += ticks;
        fake.enumeration_ready = ticks > 0;
    }
    fake.now_ms += ticks;
}

static void reachable_changed(bool reachable)
{
    configASSERT(fake.reachable_count < CALLBACKS_MAX);
    fake.reachable[fake.reachable_count++] = reachable;
}

static void reachable_reentrant(bool reachable)
{
    reachable_changed(reachable);
    /* docs/specification.md, Ownership and invariants: services use their
     * mutexes. Callback reentrancy is separate from ordinary observations. */
    power_hold_radio();
    power_release_radio();
}

static void reset_case(void)
{
    /* power_start is called once per boot (power.h). Reset every module static
     * and every fake, including the registered callback, to model a new boot. */
    s_lock = NULL;
    s_is_saving = false;
    s_mode = POWER_NEVER;
    s_radio_holds = 0;
    s_is_awake_for_user = false;
    s_reachable_changed = NULL;
    s_was_reachable = false;
    s_reachable_reported = false;
    s_stay_up = NULL;
    s_is_staying_up = false;
    s_full_speed = NULL;
    memset(&fake, 0, sizeof fake);
    fake.task = 1;
    fake.now_ms = 1000000;
    fake.bus_clock = true;
    fake.pads = true;
    fake.enumeration_ready = true;
    deadline_table_init(&fake.deadlines);
    expecting_assert = false;
}

static int64_t when(deadline_kind_t kind)
{
    return deadline_table_when(&fake.deadlines, (deadline_id_t){ kind, 0, 0 });
}

static void advance_to(int64_t at_ms)
{
    /* deadline_table.h: NONE is absence, not an instant. Report a lost schedule
     * without advancing to the sentinel and overflowing the fake delay clock. */
    CHECK(at_ms != DEADLINE_NONE);
    if (at_ms == DEADLINE_NONE) {
        return;
    }
    configASSERT(at_ms >= fake.now_ms);
    fake.now_ms = at_ms;
    deadline_id_t id;
    /* host.c, on_deadlines: dispatch the real deadline identity. Only the
     * test moves time; vTaskDelay records time without sleeping. */
    while (deadline_table_take_due(&fake.deadlines, fake.now_ms, &id)) {
        if (id.kind == DEADLINE_AWAKE_WINDOW) {
            power_awake_period_ended();
        } else if (id.kind == DEADLINE_POWER_CHECK) {
            power_check();
        } else {
            configASSERT(false);
        }
    }
}

static void check_events(const bool *events, size_t count)
{
    /* power.h, power_on_reachable: report each reachability change, only once. */
    CHECK(fake.reachable_count == count);
    for (size_t i = 0; i < count && i < fake.reachable_count; i++) {
        CHECK(fake.reachable[i] == events[i]);
    }
}

#define EVENTS(...)                                                                                          \
    check_events((const bool[]){ __VA_ARGS__ }, sizeof((const bool[]){ __VA_ARGS__ }) / sizeof(bool))

static void check_profile(bool saving)
{
    /* docs/specification.md, Power and profiles: light_sleep_enable follows
     * the effective saving state. power.h: power_is_saving exposes that state. */
    CHECK(power_is_saving() == saving);
    CHECK(fake.pm_configured);
    CHECK(fake.pm.light_sleep_enable == saving);
}

static void finish_case(void)
{
    /* docs/specification.md, Ownership and invariants; ESP-IDF esp_pm.h and
     * FreeRTOS semphr.h: valid arguments and balanced service mutex ownership. */
    CHECK(fake.invalid_arguments == 0);
    CHECK(!fake.rcc_owned);
    for (size_t i = 0; i < FAKE_HANDLES; i++) {
        CHECK(fake.mutexes[i].owner == 0);
    }
    reset_case();
}

static void start_case(power_mode_t mode, bool connected, bool callback)
{
    reset_case();
    fake.host_connected = connected;
    fake.enumerated = connected;
    if (callback) {
        power_on_reachable(reachable_changed);
    }
    power_start(mode);
}

static void test_profiles(void)
{
    for (power_mode_t mode = POWER_NEVER; mode <= POWER_AUTO; mode++) {
        for (int connected = 0; connected <= 1; connected++) {
            start_case(mode, connected, true);
            bool saving = mode == POWER_ALWAYS || (mode == POWER_AUTO && !connected);
            /* docs/specification.md, Power and profiles; power.h, enum:
             * plugged/always/auto crossed with computer versus battery/charger. */
            check_profile(saving);
            CHECK(fake.radio_on);
            CHECK(when(DEADLINE_AWAKE_WINDOW) == fake.now_ms + AWAKE_MS);
            EVENTS(true);
            if (mode == POWER_AUTO) {
                CHECK(when(DEADLINE_POWER_CHECK) == fake.now_ms + CABLE_MS);
            }
            advance_to(1000000 + AWAKE_MS - 1);
            CHECK(fake.radio_on);
            EVENTS(true);
            advance_to(1000000 + AWAKE_MS);
            CHECK(fake.radio_on == !saving);
            if (saving) {
                EVENTS(true, false);
            } else {
                EVENTS(true);
            }
            check_profile(saving);
            finish_case();
        }
    }
}

static void test_presses(void)
{
    start_case(POWER_ALWAYS, false, true);
    advance_to(fake.now_ms + AWAKE_MS);
    int64_t pressed_at = fake.now_ms;
    power_record_press();
    /* docs/specification.md, Power and profiles; power.h, awake constant:
     * a press reopens access for two minutes; renewal replaces the old end. */
    CHECK(fake.radio_on);
    CHECK(when(DEADLINE_AWAKE_WINDOW) == pressed_at + AWAKE_MS);
    EVENTS(true, false, true);
    advance_to(pressed_at + AWAKE_MS - 1);
    CHECK(fake.radio_on);
    int64_t renewed_at = fake.now_ms;
    power_record_press();
    CHECK(when(DEADLINE_AWAKE_WINDOW) == renewed_at + AWAKE_MS);
    EVENTS(true, false, true);
    advance_to(pressed_at + AWAKE_MS);
    CHECK(fake.radio_on);
    advance_to(renewed_at + AWAKE_MS - 1);
    CHECK(fake.radio_on);
    advance_to(renewed_at + AWAKE_MS);
    CHECK(!fake.radio_on);
    EVENTS(true, false, true, false);
    advance_to(renewed_at + AWAKE_MS + 1);
    CHECK(!fake.radio_on);
    EVENTS(true, false, true, false);
    power_awake_period_ended();
    EVENTS(true, false, true, false);
    finish_case();

    start_case(POWER_NEVER, false, true);
    advance_to(fake.now_ms + AWAKE_MS);
    power_record_press();
    /* power.h: plugged remains reachable continuously, without an awake limit. */
    CHECK(fake.radio_on);
    EVENTS(true);
    finish_case();
}

static void test_nested_holds(void)
{
    start_case(POWER_ALWAYS, false, true);
    advance_to(fake.now_ms + AWAKE_MS - 1);
    for (int i = 0; i < 4; i++) {
        power_hold_radio();
    }
    advance_to(fake.now_ms + 1);
    /* power.h, holds and reachable callback: radio holds nest and do not
     * extend person reachability when the awake period expires. */
    CHECK(fake.radio_on);
    EVENTS(true, false);
    /* power.h, counted holds until matching releases: reapplying the same
     * saving mode cannot discard any outstanding hold. */
    power_set_mode(POWER_ALWAYS);
    CHECK(fake.radio_on);
    for (int remaining = 3; remaining >= 0; remaining--) {
        power_release_radio();
        CHECK(fake.radio_on == (remaining > 0));
    }
    EVENTS(true, false);
    power_hold_radio();
    CHECK(fake.radio_on);
    power_release_radio();
    CHECK(!fake.radio_on);
    power_hold_radio();
    power_record_press();
    power_release_radio();
    CHECK(fake.radio_on);
    advance_to(when(DEADLINE_AWAKE_WINDOW));
    CHECK(!fake.radio_on);
    EVENTS(true, false, true, false);
    finish_case();
}

static void test_holds_across_profiles(void)
{
    start_case(POWER_ALWAYS, false, true);
    advance_to(when(DEADLINE_AWAKE_WINDOW));
    power_hold_radio();
    power_set_mode(POWER_NEVER);
    power_set_mode(POWER_ALWAYS);
    advance_to(when(DEADLINE_AWAKE_WINDOW));
    /* power.h, counted holds until matching release: a hold acquired while
     * saving survives effective profile changes. No plugged hold/release occurs. */
    CHECK(fake.radio_on);
    power_release_radio();
    CHECK(!fake.radio_on);
    /* power.h: the next matched hold/release cycle has its own lifetime. */
    power_hold_radio();
    CHECK(fake.radio_on);
    power_release_radio();
    CHECK(!fake.radio_on);
    finish_case();
}

static void test_cable_checks(void)
{
    start_case(POWER_AUTO, false, true);
    advance_to(fake.now_ms + AWAKE_MS);
    /* docs/specification.md, Power and profiles; power.h, power_check:
     * Auto checks every five seconds and reports only effective changes. */
    CHECK(!power_check());
    EVENTS(true, false);
    fake.host_connected = true;
    advance_to(fake.now_ms + CABLE_MS - 1);
    check_profile(true);
    advance_to(fake.now_ms + 1);
    check_profile(false);
    CHECK(fake.radio_on);
    EVENTS(true, false, true);
    advance_to(fake.now_ms + 1);
    check_profile(false);
    EVENTS(true, false, true);
    CHECK(!power_check());
    EVENTS(true, false, true);
    advance_to(fake.now_ms + AWAKE_MS);
    fake.host_connected = false;
    CHECK(power_check());
    check_profile(true);
    CHECK(when(DEADLINE_AWAKE_WINDOW) == fake.now_ms + AWAKE_MS);
    CHECK(fake.radio_on);
    EVENTS(true, false, true);
    advance_to(fake.now_ms + AWAKE_MS);
    CHECK(!fake.radio_on);
    EVENTS(true, false, true, false);
    CHECK(!power_check());
    finish_case();
}

static void test_setting_changes(void)
{
    start_case(POWER_ALWAYS, false, true);
    advance_to(fake.now_ms + AWAKE_MS);
    appconf_t before = { .power_saving = APPCONF_POWER_SAVING };
    appconf_t now = before;
    now.header_clock = 1;
    /* settings.h, settings_watch; specification, Power and profiles:
     * unrelated settings leave power alone; power changes take effect. */
    configASSERT(fake.watcher_count != 0);
    settings_changed(&before, &now);
    CHECK(!fake.radio_on);
    EVENTS(true, false);
    now.power_saving = APPCONF_POWER_PLUGGED;
    settings_changed(&before, &now);
    check_profile(false);
    CHECK(fake.radio_on);
    EVENTS(true, false, true);
    advance_to(when(DEADLINE_AWAKE_WINDOW));
    before = now;
    now.power_saving = APPCONF_POWER_SAVING;
    int64_t changed_at = fake.now_ms;
    settings_changed(&before, &now);
    check_profile(true);
    CHECK(fake.radio_on);
    CHECK(when(DEADLINE_AWAKE_WINDOW) == changed_at + AWAKE_MS);
    advance_to(when(DEADLINE_AWAKE_WINDOW));
    CHECK(!fake.radio_on);
    EVENTS(true, false, true, false);
    power_set_mode(POWER_ALWAYS);
    CHECK(!fake.radio_on);
    EVENTS(true, false, true, false);
    changed_at = fake.now_ms;
    power_set_mode(POWER_AUTO);
    CHECK(!fake.radio_on);
    CHECK(when(DEADLINE_POWER_CHECK) == changed_at + CABLE_MS);
    EVENTS(true, false, true, false);
    fake.host_connected = true;
    CHECK(power_check());
    check_profile(false);
    EVENTS(true, false, true, false, true);
    /* power.h, power_check handles Auto's deadline; leaving Auto must
     * cancel that identity while preserving other owners' deadlines. */
    CHECK(when(DEADLINE_POWER_CHECK) != DEADLINE_NONE);
    configASSERT(deadlines_set_in(DEADLINE_POWER_CHECK, 1, 0, CABLE_MS + 1));
    power_set_mode(POWER_NEVER);
    CHECK(when(DEADLINE_POWER_CHECK) == DEADLINE_NONE);
    CHECK(deadline_table_when(&fake.deadlines, (deadline_id_t){ DEADLINE_POWER_CHECK, 1, 0 }) !=
          DEADLINE_NONE);
    deadlines_cancel(DEADLINE_POWER_CHECK, 1, 0);
    fake.host_connected = false;
    CHECK(!power_check());
    check_profile(false);
    power_set_mode(POWER_ALWAYS);
    CHECK(!power_check());
    check_profile(true);
    advance_to(when(DEADLINE_AWAKE_WINDOW));
    CHECK(!fake.radio_on);
    finish_case();
}

static void test_auto_setting(void)
{
    for (int connected = 0; connected < 2; connected++) {
        start_case(connected ? POWER_ALWAYS : POWER_NEVER, connected != 0, true);
        appconf_t before = { .power_saving = connected ? APPCONF_POWER_SAVING : APPCONF_POWER_PLUGGED };
        appconf_t now = { .power_saving = APPCONF_POWER_AUTO };
        int64_t   changed_at = fake.now_ms;
        settings_changed(&before, &now);
        /* settings.h notifies the registered watcher; specification.md, Power
         * and profiles: saved Auto follows USB and schedules five-second checks,
         * including subsequent cable changes in both directions. */
        check_profile(!connected);
        CHECK(when(DEADLINE_POWER_CHECK) == changed_at + CABLE_MS);
        CHECK(fake.radio_on);
        CHECK(when(DEADLINE_AWAKE_WINDOW) == changed_at + AWAKE_MS);
        for (int change = 0; change < 2; change++) {
            fake.host_connected = change == 0 ? !connected : connected != 0;
            int64_t due = when(DEADLINE_POWER_CHECK);
            if (due == DEADLINE_NONE) {
                CHECK(due != DEADLINE_NONE);
                break;
            }
            advance_to(due - 1);
            check_profile(change == 0 ? !connected : connected != 0);
            advance_to(due);
            check_profile(!fake.host_connected);
            CHECK(when(DEADLINE_POWER_CHECK) == fake.now_ms + CABLE_MS);
            CHECK(when(DEADLINE_AWAKE_WINDOW) == fake.now_ms + AWAKE_MS);
            CHECK(fake.radio_on);
        }
        finish_case();
    }
}

static bool sleep_inhibited(void)
{
    for (size_t i = 0; i < FAKE_HANDLES; i++) {
        /* ESP-IDF esp_pm/pm_impl.c, get_lowest_allowed_mode: CPU_MAX,
         * APB_MAX and NO_LIGHT_SLEEP each select a mode above LIGHT_SLEEP. */
        if (fake.pm_locks[i].live && fake.pm_locks[i].depth > 0) {
            return true;
        }
    }
    return false;
}

static void test_usb(void)
{
    start_case(POWER_AUTO, false, true);
    advance_to(fake.now_ms + AWAKE_MS);
    fake.enumeration_ready = false;
    power_record_press();
    /* specification, Power and profiles: a button allows USB enumeration
     * after sleep. HAL usb_serial_jtag_ll.h: both line pulls determine attachment.
     * Check an actual detached interval and final attachment, not write order
     * or a duration absent from the specification. */
    CHECK(fake.delay_ticks > 0);
    CHECK(fake.off_bus_ms > 0);
    CHECK(!fake.delayed_attached);
    CHECK(fake.enumeration_ready);
    CHECK(usb_attached());
    CHECK(sleep_inhibited());
    fake.host_connected = true;
    CHECK(usb_serial_jtag_is_connected());
    CHECK(fake.enumerated);
    CHECK(power_check());
    check_profile(false);
    CHECK(!fake.console_dropped);
    advance_to(when(DEADLINE_AWAKE_WINDOW));
    CHECK(!sleep_inhibited());
    finish_case();

    start_case(POWER_ALWAYS, true, true);
    advance_to(fake.now_ms + AWAKE_MS);
    power_record_press();
    power_set_mode(POWER_NEVER);
    power_set_mode(POWER_AUTO);
    /* specification, Hardware and Power and profiles: the USB-JTAG console
     * remains usable with a computer connected, including during Auto. */
    CHECK(usb_attached());
    CHECK(!fake.console_dropped);
    CHECK(fake.off_bus_ms == 0);
    finish_case();

    reset_case();
    fake.bus_clock = false;
    fake.pads = false;
    fake.pull_override = true;
    power_start(POWER_ALWAYS);
    /* specification, Power and profiles: after power-up and a press, the
     * user can reach the device. Restore the USB state left by sleep. */
    CHECK(usb_attached());
    CHECK(fake.radio_on);
    CHECK(fake.reachable_count == 0);
    advance_to(when(DEADLINE_AWAKE_WINDOW));
    CHECK(!fake.radio_on);
    finish_case();
}

static void fill_deadlines(void)
{
    for (int i = 0; i < DEADLINES_MAX; i++) {
        configASSERT(deadlines_set_in(DEADLINE_SCENE_TIMER, 7, i, AWAKE_MS));
    }
}

static void test_failures(void)
{
    reset_case();
    fake.fail_mutex_create = true;
    expecting_assert = true;
    if (setjmp(expected_assert) == 0) {
        power_start(POWER_ALWAYS);
        /* FreeRTOS semphr.h, xSemaphoreCreateMutex: allocation returns NULL;
         * configASSERT must stop use of a NULL synchronization object. */
        CHECK(false);
    }
    expecting_assert = false;
    CHECK(fake.mutex_failed);
    CHECK(s_lock == NULL);
    finish_case();

    reset_case();
    fake.fail_pm_create = 2; /* the work lock, then the cable's */
    power_on_reachable(reachable_changed);
    power_start(POWER_AUTO);
    /* ESP-IDF esp_pm.h: allocation can fail without returning a handle.
     * specification, Power and profiles: the user window/radio still work. */
    CHECK(fake.pm_create_failed);
    CHECK(s_stay_up == NULL && s_full_speed == NULL);
    CHECK(fake.radio_on);
    EVENTS(true);
    power_record_press();
    CHECK(sleep_inhibited());
    advance_to(when(DEADLINE_AWAKE_WINDOW));
    CHECK(!sleep_inhibited());
    CHECK(!fake.radio_on);
    EVENTS(true, false);
    finish_case();

    start_case(POWER_NEVER, false, true);
    fake.fail_pm_configure = true;
    power_set_mode(POWER_ALWAYS);
    /* ESP-IDF esp_pm.h: configure can return NOT_SUPPORTED without applying
     * the config. The radio and reachability promises are independent of PM. */
    CHECK(fake.pm_configure_failed);
    CHECK(!fake.pm.light_sleep_enable);
    CHECK(power_is_saving());
    CHECK(fake.radio_on);
    advance_to(when(DEADLINE_AWAKE_WINDOW));
    CHECK(!fake.radio_on);
    EVENTS(true, false);
    power_set_mode(POWER_NEVER);
    power_set_mode(POWER_ALWAYS);
    check_profile(true);
    finish_case();

    reset_case();
    fill_deadlines();
    power_start(POWER_AUTO);
    /* deadline_table.h: a full table refuses new identities, changes none.
     * Exercise both failed schedules in power_start, then release capacity.
     * Power and profiles: a subsequent press renews the awake window. */
    CHECK(fake.deadline_failed);
    CHECK(when(DEADLINE_AWAKE_WINDOW) == DEADLINE_NONE);
    CHECK(when(DEADLINE_POWER_CHECK) == DEADLINE_NONE);
    CHECK(fake.radio_on);
    deadlines_cancel(DEADLINE_SCENE_TIMER, 7, 0);
    deadlines_cancel(DEADLINE_SCENE_TIMER, 7, 1);
    power_record_press();
    CHECK(when(DEADLINE_AWAKE_WINDOW) == fake.now_ms + AWAKE_MS);
    CHECK(!power_check());
    CHECK(when(DEADLINE_POWER_CHECK) == fake.now_ms + CABLE_MS);
    finish_case();
}

static void test_contention(void)
{
    for (int operation = 0; operation < 6; operation++) {
        start_case(POWER_AUTO, false, true);
        advance_to(when(DEADLINE_AWAKE_WINDOW));
        power_hold_radio();
        fake.holds_before_contention = 1;
        fake.saving_before_contention = power_is_saving();
        fake.interleave_release = operation == 0;
        fake.task = 2;
        configASSERT(xSemaphoreTake(s_lock, 0) == pdTRUE);
        fake.task = 1;
        fake.competing_release = true;
        /* specification, Ownership and invariants; power.h "Any task":
         * each operation waits for a competing service owner before reading
         * or changing protected state. wifi_set_radio checks that ownership. */
        switch (operation) {
        case 0:
            power_hold_radio();
            break;
        case 1:
            power_release_radio();
            break;
        case 2:
            power_record_press();
            break;
        case 3:
            power_awake_period_ended();
            break;
        case 4:
            power_set_mode(POWER_ALWAYS);
            break;
        case 5:
            fake.host_connected = true;
            power_check();
            break;
        }
        CHECK(fake.contentions == 1 && !fake.competing_release);
        CHECK(s_lock->owner == 0);
        CHECK(fake.radio_on == (operation != 1));
        if (operation != 1) {
            /* power.h: match the remaining hold in saving mode, including
             * the waiter's new hold after the interleaved owner's release. */
            power_set_mode(POWER_ALWAYS);
            power_release_radio();
            /* power.h: once the waiter's final hold is released, saving must
             * turn the radio off even after an interleaved owner's release. */
            if (when(DEADLINE_AWAKE_WINDOW) != DEADLINE_NONE) {
                advance_to(when(DEADLINE_AWAKE_WINDOW));
            }
            CHECK(!fake.radio_on);
        }
        finish_case();
    }
}

static void test_reentrancy(void)
{
    reset_case();
    power_on_reachable(reachable_reentrant);
    power_start(POWER_ALWAYS);
    advance_to(when(DEADLINE_AWAKE_WINDOW));
    EVENTS(true, false);
    CHECK(!fake.radio_on);
    power_hold_radio();
    CHECK(fake.radio_on);
    power_release_radio();
    CHECK(!fake.radio_on);
    power_record_press();
    CHECK(fake.radio_on);
    EVENTS(true, false, true);
    advance_to(when(DEADLINE_AWAKE_WINDOW));
    CHECK(!fake.radio_on);
    EVENTS(true, false, true, false);
    finish_case();
}

static void test_fake_contracts(void)
{
    for (esp_pm_lock_type_t type = ESP_PM_CPU_FREQ_MAX; type < ESP_PM_LOCK_MAX; type++) {
        reset_case();
        esp_pm_lock_handle_t lock = NULL;
        /* ESP-IDF pm_impl.c, get_lowest_allowed_mode: any held PM lock selects
         * an active mode. Recursive acquisition inhibits sleep until final release. */
        CHECK(!sleep_inhibited());
        CHECK(esp_pm_lock_create(type, 0, NULL, &lock) == ESP_OK);
        CHECK(!sleep_inhibited());
        CHECK(esp_pm_lock_acquire(lock) == ESP_OK);
        CHECK(esp_pm_lock_acquire(lock) == ESP_OK);
        CHECK(sleep_inhibited());
        CHECK(esp_pm_lock_release(lock) == ESP_OK);
        CHECK(sleep_inhibited());
        CHECK(esp_pm_lock_release(lock) == ESP_OK);
        CHECK(!sleep_inhibited());
        finish_case();
    }
    reset_case();
    esp_pm_lock_handle_t lock = NULL;
    struct esp_pm_lock   foreign = { 0 };
    esp_pm_config_t      config = { .min_freq_mhz = 160, .max_freq_mhz = 80 };
    /* ESP-IDF esp_pm.h: invalid arguments/handles fail; locks are recursive,
     * an unacquired release fails, and failed creation never supplies a handle. */
    CHECK(esp_pm_configure(&config) == ESP_ERR_INVALID_ARG);
    config = (esp_pm_config_t){ .min_freq_mhz = 0, .max_freq_mhz = 999 };
    CHECK(esp_pm_configure(&config) == ESP_ERR_INVALID_ARG);
    CHECK(esp_pm_configure(NULL) == ESP_ERR_INVALID_ARG);
    CHECK(esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, NULL, NULL) == ESP_ERR_INVALID_ARG);
    CHECK(esp_pm_lock_acquire(NULL) == ESP_ERR_INVALID_ARG);
    CHECK(esp_pm_lock_acquire(&foreign) == ESP_ERR_INVALID_ARG);
    CHECK(esp_pm_lock_release(NULL) == ESP_ERR_INVALID_ARG);
    CHECK(esp_pm_lock_release(&foreign) == ESP_ERR_INVALID_ARG);
    CHECK(esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, NULL, &lock) == ESP_OK);
    CHECK(esp_pm_lock_release(lock) == ESP_ERR_INVALID_STATE);
    CHECK(esp_pm_lock_acquire(lock) == ESP_OK);
    CHECK(esp_pm_lock_acquire(lock) == ESP_OK);
    CHECK(esp_pm_lock_release(lock) == ESP_OK);
    CHECK(lock->depth > 0);
    CHECK(esp_pm_lock_release(lock) == ESP_OK);
    CHECK(lock->depth == 0);
    fake.fail_pm_create = 1;
    lock = NULL;
    CHECK(esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, NULL, &lock) == ESP_ERR_NO_MEM);
    CHECK(lock == NULL);
    expecting_assert = true;
    if (setjmp(expected_assert) == 0) {
        esp_pm_lock_create((esp_pm_lock_type_t)999, 0, NULL, &lock);
        CHECK(false);
    }
    expecting_assert = false;

    SemaphoreHandle_t mutex = xSemaphoreCreateMutex();
    /* FreeRTOS semphr.h: ordinary mutexes have one owner, are nonrecursive,
     * zero-time takes fail when held, and unmatched gives cannot succeed. */
    CHECK(xSemaphoreGive(mutex) == pdFALSE);
    CHECK(xSemaphoreTake(mutex, 0) == pdTRUE);
    CHECK(xSemaphoreTake(mutex, 0) == pdFALSE);
    fake.task = 2;
    CHECK(xSemaphoreTake(mutex, 0) == pdFALSE);
    expecting_assert = true;
    if (setjmp(expected_assert) == 0) {
        xSemaphoreGive(mutex);
        CHECK(false);
    }
    fake.task = 1;
    if (setjmp(expected_assert) == 0) {
        xSemaphoreTake(NULL, 0);
        CHECK(false);
    }
    struct power_fake_mutex foreign_mutex = { 0 };
    if (setjmp(expected_assert) == 0) {
        xSemaphoreGive(&foreign_mutex);
        CHECK(false);
    }
    if (setjmp(expected_assert) == 0) {
        xSemaphoreTake(mutex, portMAX_DELAY);
        CHECK(false);
    }
    expecting_assert = false;
    CHECK(xSemaphoreGive(mutex) == pdTRUE);
    CHECK(xSemaphoreGive(mutex) == pdFALSE);
    reset_case();
    /* HAL pull controls: D- pull-up is neither full-speed attachment nor
     * valid detachment; only an actual detached interval permits enumeration. */
    fake.enumeration_ready = false;
    usb_serial_jtag_pull_override_vals_t pulls = { .dm_pu = true };
    usb_serial_jtag_ll_phy_enable_pull_override(&pulls);
    CHECK(!usb_attached() && !usb_detached());
    vTaskDelay(1);
    CHECK(fake.off_bus_ms == 0 && !fake.enumeration_ready);
    fake.host_connected = true;
    usb_serial_jtag_ll_phy_disable_pull_override();
    CHECK(!usb_serial_jtag_is_connected());
    pulls = (usb_serial_jtag_pull_override_vals_t){ 0 };
    usb_serial_jtag_ll_phy_enable_pull_override(&pulls);
    CHECK(usb_detached() && !usb_attached());
    vTaskDelay(1);
    CHECK(fake.off_bus_ms == 1 && fake.enumeration_ready);
    usb_serial_jtag_ll_phy_disable_pull_override();
    CHECK(usb_serial_jtag_is_connected());
    CHECK(fake.enumerated);
    reset_case();
    /* deadline_table.h: invalid identities, capacity and replacement rules.
     * The fake uses that real table so refusals retain its actual semantics. */
    CHECK(!deadlines_set_in((deadline_kind_t)256, 0, 0, 0));
    CHECK(!deadlines_set_in(DEADLINE_AWAKE_WINDOW, 0, INT16_MAX + 1, 0));
    fill_deadlines();
    CHECK(!deadlines_set_in(DEADLINE_AWAKE_WINDOW, 0, 0, AWAKE_MS));
    CHECK(deadlines_set_in(DEADLINE_SCENE_TIMER, 7, 0, 1));
    reset_case();
}

static void watcher_before(const appconf_t *before, const appconf_t *now)
{
    (void)before;
    (void)now;
    /* settings.h: this subscriber precedes the power subscriber. */
    CHECK(power_is_saving());
    reachable_changed(false);
}

static void watcher_after(const appconf_t *before, const appconf_t *now)
{
    (void)before;
    (void)now;
    /* settings.h: this subscriber follows the power subscriber. */
    CHECK(!power_is_saving());
    reachable_changed(true);
}

static void test_watcher_registry(void)
{
    reset_case();
    settings_watch(watcher_before);
    power_start(POWER_ALWAYS);
    settings_watch(watcher_after);
    appconf_t before = { .power_saving = APPCONF_POWER_SAVING };
    appconf_t now = { .power_saving = APPCONF_POWER_PLUGGED };
    settings_changed(&before, &now);
    /* settings.h: preserve every subscriber and its registration order. */
    EVENTS(false, true);
    CHECK(!power_is_saving());
    finish_case();

    reset_case();
    for (size_t i = 0; i < sizeof fake.watchers / sizeof fake.watchers[0]; i++) {
        settings_watch(watcher_before);
    }
    /* Exercise this fake's full-registry refusal without assigning a product
     * capacity. settings.h promises registration order, checked above. */
    expecting_assert = true;
    bool refused = false;
    if (setjmp(expected_assert) == 0) {
        power_start(POWER_ALWAYS);
    } else {
        refused = true;
    }
    expecting_assert = false;
    CHECK(refused);
    finish_case();
}

/* Findings are deliberately excluded from the ordinary build. Define this
 * only to reproduce the documented mismatch, never to weaken an expectation. */
#ifdef POWER_FINDINGS
static void finding_plugged_holds(void)
{
    start_case(POWER_NEVER, true, false);
    power_hold_radio();
    power_hold_radio();
    power_set_mode(POWER_ALWAYS);
    advance_to(when(DEADLINE_AWAKE_WINDOW));
    /* power.h, power_hold_radio/power_release_radio: both calls do nothing
     * in the plugged profile. Those holds must not survive a profile change. */
    CHECK(!fake.radio_on);
    finish_case();

    start_case(POWER_ALWAYS, true, false);
    power_hold_radio();
    power_set_mode(POWER_NEVER);
    power_release_radio();
    power_set_mode(POWER_ALWAYS);
    advance_to(when(DEADLINE_AWAKE_WINDOW));
    /* power.h, same contract: a release while plugged is a no-op and cannot
     * consume a hold previously acquired while saving. */
    CHECK(fake.radio_on);
    finish_case();
}
#endif

static void test_idle_speed(void)
{
    /* power.c, CPU_IDLE_MHZ: the processor slows between works only while saving and outside
     * the awake period; a work holds full speed. */
    start_case(POWER_ALWAYS, false, false);
    CHECK(fake.pm.min_freq_mhz == 160 && fake.pm.max_freq_mhz == 160);
    advance_to(fake.now_ms + AWAKE_MS);
    CHECK(fake.pm.min_freq_mhz == 40 && fake.pm.light_sleep_enable);
    power_work_begin();
    power_work_begin();
    CHECK(s_full_speed != NULL && s_full_speed->type == ESP_PM_CPU_FREQ_MAX && s_full_speed->depth == 2);
    power_work_end();
    power_work_end();
    CHECK(s_full_speed->depth == 0);
    power_record_press();
    CHECK(fake.pm.min_freq_mhz == 160);
    advance_to(fake.now_ms + AWAKE_MS);
    CHECK(fake.pm.min_freq_mhz == 40);
    power_set_mode(POWER_NEVER);
    CHECK(fake.pm.min_freq_mhz == 160 && !fake.pm.light_sleep_enable);
    finish_case();

    /* Without the lock nothing would hold full speed for a work: the processor stays fast. */
    reset_case();
    fake.fail_pm_create = 1;
    power_start(POWER_ALWAYS);
    CHECK(s_full_speed == NULL);
    advance_to(fake.now_ms + AWAKE_MS);
    CHECK(fake.pm.min_freq_mhz == 160 && fake.pm.light_sleep_enable);
    power_work_begin();
    power_work_end();
    finish_case();
}

int main(int argc, char **argv)
{
    void (*const cases[])(
        void) = { test_profiles,         test_presses,      test_nested_holds, test_cable_checks,
                  test_setting_changes,  test_auto_setting, test_usb,          test_failures,
                  test_fake_contracts,   test_contention,   test_reentrancy,   test_holds_across_profiles,
                  test_watcher_registry, test_idle_speed };
    bool reverse = argc > 1 && strcmp(argv[1], "reverse") == 0;
    for (size_t n = 0; n < sizeof cases / sizeof cases[0]; n++) {
        size_t i = reverse ? sizeof cases / sizeof cases[0] - 1 - n : n;
        cases[i]();
    }
#ifdef POWER_FINDINGS
    finding_plugged_holds();
#endif
    REPORT();
}
