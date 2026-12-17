/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "power.h"
#include "settings.h"

#include "esp_log.h"
#include "driver/usb_serial_jtag.h"
#include "hal/usb_serial_jtag_ll.h"
#include "esp_pm.h"
#include "esp_private/periph_ctrl.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "deadlines.h"
#include "wifi.h"

static const char *TAG = "power";

#define CPU_MHZ      160
/* While power saving and between the awake periods, the processor waits at the crystal's
 * frequency: a panel refresh (BUSY, the reset) is mostly waiting. The main event loop and the
 * poller hold CPU_MHZ while they work (power_work_begin); the radio raises the frequency
 * through the lock its driver holds while it is on. */
#define CPU_IDLE_MHZ 40

static SemaphoreHandle_t s_lock;
static bool              s_is_saving;
static power_mode_t      s_mode; /* what the user chose; s_is_saving follows from it */
static int               s_radio_holds;
static bool              s_is_awake_for_user; /* the while after a press */

/* Called when reachability changes: always while plugged, for the awake period after a
 * press while saving. Person-facing work (the network name) runs then, not on every poll. */
static void (*s_reachable_changed)(bool is_reachable);
static bool s_was_reachable;
static bool s_reachable_reported;

void power_on_reachable(void (*changed)(bool is_reachable))
{
    s_reachable_changed = changed;
}

/* Called without the lock held: the callback may be slow. */
static void notify_reachable(void)
{
    bool is_reachable = !s_is_saving || s_is_awake_for_user;
    if (s_reachable_changed != NULL && (!s_reachable_reported || is_reachable != s_was_reachable)) {
        s_reachable_reported = true;
        s_was_reachable = is_reachable;
        s_reachable_changed(is_reachable);
    }
}

/* Requires the lock. The radio is off only while power saving is on, no radio hold is
 * taken and the device is not awake for the user. */
static void apply_radio(void)
{
    wifi_set_radio(!s_is_saving || s_radio_holds > 0 || s_is_awake_for_user);
}

static esp_pm_lock_handle_t s_full_speed;

/* Requires the lock. */
static void apply_sleep(void)
{
    bool            is_idle_slow = s_is_saving && !s_is_awake_for_user && s_full_speed != NULL;
    esp_pm_config_t config = {
        .max_freq_mhz = CPU_MHZ,
        .min_freq_mhz = is_idle_slow ? CPU_IDLE_MHZ : CPU_MHZ,
        .light_sleep_enable = s_is_saving,
    };
    esp_err_t result = esp_pm_configure(&config);
    if (result != ESP_OK) {
        ESP_LOGW(TAG, "sleep not %s: %s", s_is_saving ? "allowed" : "forbidden", esp_err_to_name(result));
    }
}

/* Keeps the chip awake after a press when the cable decides the profile: a sleeping
 * chip's USB is off, so a computer plugged in meanwhile would not be detected. */
static esp_pm_lock_handle_t s_stay_up;
static bool                 s_is_staying_up;

/* Requires the lock. */
static void stay_up(bool wanted)
{
    if (s_stay_up == NULL) {
        esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "cable", &s_stay_up);
    }
    if (s_stay_up == NULL || wanted == s_is_staying_up) {
        return;
    }
    s_is_staying_up = wanted;
    if (wanted) {
        esp_pm_lock_acquire(s_stay_up);
    } else {
        esp_pm_lock_release(s_stay_up);
    }
}

#define OFF_THE_BUS_MS 200

/* Restores the power-up state of the chip's USB: clocked, on its pads, own pull-up on D+,
 * no override. Sleep takes the USB off the bus, and a restart does not reset that part of
 * the chip, so a wrong state persists until it is written out. */
static void restore_usb(void)
{
    const usb_serial_jtag_pull_override_vals_t usb_attached = { .dp_pu = true };
    PERIPH_RCC_ATOMIC()
    {
        usb_serial_jtag_ll_enable_bus_clock(true);
    }
    usb_serial_jtag_ll_phy_enable_pad(true);
    usb_serial_jtag_ll_phy_enable_pull_override(&usb_attached);
    usb_serial_jtag_ll_phy_disable_pull_override();
}

/* Re-enumerates on the host computer. A host that found the device asleep when the cable
 * went in stopped asking for its descriptor and queries only a newly appeared device, so
 * the device leaves the bus for OFF_THE_BUS_MS. Skipped while connected: that would drop
 * the console. */
#define OFF_THE_BUS_MS 200

static void show_to_the_computer(void)
{
    if (usb_serial_jtag_is_connected()) {
        return;
    }
    const usb_serial_jtag_pull_override_vals_t usb_detached = { 0 };
    usb_serial_jtag_ll_phy_enable_pull_override(&usb_detached);
    vTaskDelay(pdMS_TO_TICKS(OFF_THE_BUS_MS));
    restore_usb();
}

void power_awake_period_ended(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_is_awake_for_user = false;
    stay_up(false);
    apply_radio();
    apply_sleep();
    xSemaphoreGive(s_lock);
    notify_reachable();
}

/* Requires the lock. */
static void stay_awake_for_user(void)
{
    s_is_awake_for_user = true;
    stay_up(s_mode == POWER_AUTO);
    deadlines_set_in(DEADLINE_AWAKE_WINDOW, 0, 0, POWER_AWAKE_AFTER_PRESS_MS);
}

#define CHECK_EVERY_MS 5000

static bool is_to_save(power_mode_t mode)
{
    return mode == POWER_ALWAYS || (mode == POWER_AUTO && !usb_serial_jtag_is_connected());
}

static void retry_later(void)
{
    if (s_mode == POWER_AUTO) {
        deadlines_set_in(DEADLINE_POWER_CHECK, 0, 0, CHECK_EVERY_MS);
    } else {
        deadlines_cancel(DEADLINE_POWER_CHECK, 0, 0);
    }
}

/* Sets the saving state. Returns true when it changed. */
static bool set_saving(bool is_saving)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool changed = s_is_saving != is_saving;
    s_is_saving = is_saving;
    if (changed) {
        /* A person is present: the setting was saved or the cable changed. */
        stay_awake_for_user();
        apply_radio();
        apply_sleep();
    }
    xSemaphoreGive(s_lock);
    if (changed) {
        notify_reachable();
        ESP_LOGI(TAG, "%s", is_saving ? "saving power" : "not saving power");
    }
    return changed;
}

static void follow_settings(const appconf_t *before, const appconf_t *now)
{
    if (before->power_saving != now->power_saving) {
        power_set_mode((power_mode_t)now->power_saving);
    }
}

void power_start(power_mode_t mode)
{
    settings_watch(follow_settings);
    s_lock = xSemaphoreCreateMutex();
    configASSERT(s_lock != NULL);
    s_mode = mode;
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "work", &s_full_speed) != ESP_OK) {
        s_full_speed = NULL; /* the processor then never slows down */
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_is_saving = is_to_save(mode);
    stay_awake_for_user();
    apply_radio();
    apply_sleep();
    xSemaphoreGive(s_lock);
    notify_reachable();
    retry_later();
    /* Not re-enumerated: the cable state is unknown this early, and a connected computer
     * would lose the console at every start. */
    restore_usb();
    ESP_LOGI(TAG, "%s", s_is_saving ? "saving power" : "not saving power");
}

void power_set_mode(power_mode_t mode)
{
    if (s_lock == NULL) {
        return;
    }
    s_mode = mode;
    set_saving(is_to_save(mode));
    retry_later();
    show_to_the_computer();
}

bool power_check(void)
{
    if (s_lock == NULL || s_mode != POWER_AUTO) {
        return false;
    }
    bool changed = set_saving(is_to_save(POWER_AUTO));
    retry_later();
    return changed;
}

bool power_is_saving(void)
{
    return s_is_saving;
}

void power_hold_radio(void)
{
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_radio_holds++;
    apply_radio();
    xSemaphoreGive(s_lock);
}

void power_release_radio(void)
{
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_radio_holds > 0) {
        s_radio_holds--;
    }
    apply_radio();
    xSemaphoreGive(s_lock);
}

void power_record_press(void)
{
    if (s_lock == NULL || !s_is_saving) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool was_awake = s_is_awake_for_user;
    stay_awake_for_user();
    apply_radio();
    if (!was_awake) {
        apply_sleep();
    }
    xSemaphoreGive(s_lock);
    notify_reachable();
    if (!was_awake) {
        /* Only the first press after a rest: re-enumeration takes a moment. */
        show_to_the_computer();
    }
}

void power_work_begin(void)
{
    if (s_full_speed != NULL) {
        esp_pm_lock_acquire(s_full_speed);
    }
}

void power_work_end(void)
{
    if (s_full_speed != NULL) {
        esp_pm_lock_release(s_full_speed);
    }
}
