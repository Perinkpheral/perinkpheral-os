/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "display.h"

#include <string.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"

#include "epd.h"
#include "deadlines.h"
#include "frame_box.h"
#include "units.h"

_Static_assert(DISPLAY_WIDTH == EPD_W && DISPLAY_HEIGHT == EPD_H,
               "the display service is sized for this panel");

static const char *TAG = "display";

/* How long the panel stays out of deep sleep after a partial refresh that a press, a request or
 * a row of pictures caused, so that the next one needs no reset. The chip does not enter light
 * sleep meanwhile; after a data refresh, which nothing follows soon, the panel sleeps at once. */
#define PANEL_AWAKE_MS               1500
#define KEEPALIVE_WITHOUT_A_FRAME_MS (60 * 1000)
/* A failed keep-alive refresh is retried after this: nothing else redraws a static screen, and a
 * minute suits a panel that has just timed out. */
#define KEEPALIVE_RETRY_MS           (60 * 1000)
#define WHITE_BYTE                   0xFF

static uint8_t s_shown[DISPLAY_FRAME_SIZE];
/* False after a reset and after a failed refresh: the panel holds something other than s_shown,
 * so the next frame is sent even when it equals s_shown. */
static bool s_shown_is_on_panel;
/* A frame reached the panel since the start: s_shown is a picture to put back, not the blank
 * it starts as. */
static bool              s_shown_is_a_frame;
static refresh_policy_t  s_policy;
static SemaphoreHandle_t s_lock;

static refresh_policy_cfg_t s_cfg;

static const frame_box_t WHOLE_FRAME = EPD_WHOLE_FRAME;

/* Where the previous refresh changed the picture. A partial refresh sends only the changed part,
 * together with this one: the controller either copies the sent frame over its comparison frame
 * or swaps the two, so both are the same everywhere else. */
static frame_box_t s_changed_last_time;

/* What a partial refresh has to send for the panel to show `frame`. */
static frame_box_t window_for(const uint8_t *frame)
{
    if (!s_shown_is_on_panel) {
        return WHOLE_FRAME;
    }
    frame_box_t changed = frame_box_of_change(s_shown, frame, EPD_COLUMNS, DISPLAY_HEIGHT);
    frame_box_t window = frame_box_join(&changed, &s_changed_last_time);
    return frame_box_is_empty(&window) ? WHOLE_FRAME : window;
}

static int64_t now_ms(void)
{
    return esp_timer_get_time() / US_PER_MS;
}

/* With the lock held: the cleaning refresh, due keepalive_ms after the last full one. */
static void expect_keepalive(void)
{
    deadlines_set_in(DEADLINE_PANEL_KEEPALIVE, 0, 0,
                     refresh_policy_wait_ms(&s_policy, &s_cfg, REFRESH_FOR_KEEPALIVE, now_ms()));
}

/* Asks the policy and drives the panel. REFRESH_NONE: the policy refused. Call with the lock
 * held. */
static refresh_kind_t refresh_panel(const uint8_t *frame, refresh_reason_t why, esp_err_t *err)
{
    int64_t        started_ms = now_ms();
    refresh_kind_t kind = refresh_policy_decide(&s_policy, &s_cfg, why, started_ms);
    if (kind == REFRESH_NONE) {
        return kind;
    }
    frame_box_t changed = s_shown_is_on_panel
                              ? frame_box_of_change(s_shown, frame, EPD_COLUMNS, DISPLAY_HEIGHT)
                              : WHOLE_FRAME;
    frame_box_t window = WHOLE_FRAME;
    if (kind == REFRESH_FULL) {
        /* The cleaning refresh takes the normal waveform, which clears better than the fast. */
        *err = epd_show_full(frame, s_cfg.full_is_fast && why != REFRESH_FOR_KEEPALIVE);
        deadlines_cancel(DEADLINE_PANEL_SLEEP, 0, 0);
    } else {
        window = window_for(frame);
        bool stays_awake = refresh_policy_expects_more(why);
        *err = epd_show_partial(frame, &window, stays_awake);
        if (*err == ESP_OK && stays_awake) {
            deadlines_set_in(DEADLINE_PANEL_SLEEP, 0, 0, PANEL_AWAKE_MS);
        } else {
            epd_sleep(); /* never left awake after a fault, nor after data */
            deadlines_cancel(DEADLINE_PANEL_SLEEP, 0, 0);
        }
    }
    /* A full refresh leaves the controller's two frames the same. */
    s_changed_last_time = kind == REFRESH_FULL ? (frame_box_t){ 0, 0, 0, 0 } : changed;
    if (*err != ESP_OK) {
        s_changed_last_time = WHOLE_FRAME;
    }
    int64_t finished_ms = now_ms();
    /* Counted from the start: a redraw on the minute would otherwise come a refresh early every
     * time and slip later and later. */
    refresh_policy_record(&s_policy, kind, why, started_ms);
    expect_keepalive();

    const char *kind_name = kind == REFRESH_FULL ? "full" : "partial";
    int         took_ms = (int)(finished_ms - started_ms);
    if (*err == ESP_OK) {
        ESP_LOGI(TAG, "%s refresh, %d bytes, %d ms", kind_name, window.columns * window.rows, took_ms);
    } else {
        ESP_LOGW(TAG, "%s refresh: %s after %d ms", kind_name, esp_err_to_name(*err), took_ms);
        /* The panel holds half a picture: the next refresh is a full one, as after power-up. */
        refresh_policy_init(&s_policy);
    }
    return kind;
}

void display_keepalive(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = ESP_OK;
    if (!s_shown_is_a_frame) {
        /* Nothing was shown since the start: no picture exists yet to refresh the panel with. */
        deadlines_set_in(DEADLINE_PANEL_KEEPALIVE, 0, 0, KEEPALIVE_WITHOUT_A_FRAME_MS);
    } else if (refresh_panel(s_shown, REFRESH_FOR_KEEPALIVE, &err) != REFRESH_NONE) {
        s_shown_is_on_panel = err == ESP_OK;
        if (err != ESP_OK) {
            deadlines_set_in(DEADLINE_PANEL_KEEPALIVE, 0, 0, KEEPALIVE_RETRY_MS);
        }
    } else {
        /* Came early: the setting changed since. Reschedule at its time. */
        expect_keepalive();
    }
    xSemaphoreGive(s_lock);
}

void display_rest(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    epd_sleep();
    deadlines_cancel(DEADLINE_PANEL_SLEEP, 0, 0);
    xSemaphoreGive(s_lock);
}

void display_set_policy(const refresh_policy_cfg_t *policy)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_cfg = *policy;
    /* The hours may be fewer now: waiting until the old ones ran out is too late. */
    deadlines_set_in(DEADLINE_PANEL_KEEPALIVE, 0, 0,
                     refresh_policy_wait_ms(&s_policy, &s_cfg, REFRESH_FOR_KEEPALIVE, now_ms()));
    xSemaphoreGive(s_lock);
}

void display_start(const refresh_policy_cfg_t *policy)
{
    s_cfg = *policy;
    memset(s_shown, WHITE_BYTE, sizeof s_shown);
    s_shown_is_on_panel = false;
    s_shown_is_a_frame = false;
    s_changed_last_time = WHOLE_FRAME;
    refresh_policy_init(&s_policy);
    s_lock = xSemaphoreCreateMutex();
    configASSERT(s_lock != NULL);

    epd_config_t cfg = {
        .mosi_gpio = CONFIG_APP_EPD_MOSI_GPIO,
        .sclk_gpio = CONFIG_APP_EPD_SCLK_GPIO,
        .cs_gpio = CONFIG_APP_EPD_CS_GPIO,
        .dc_gpio = CONFIG_APP_EPD_DC_GPIO,
        .rst_gpio = CONFIG_APP_EPD_RST_GPIO,
        .busy_gpio = CONFIG_APP_EPD_BUSY_GPIO,
    };
    ESP_ERROR_CHECK(epd_init(&cfg));
    /* Woken from deep sleep, the one that was due before it still is. */
    if (!deadlines_has(DEADLINE_PANEL_KEEPALIVE, 0, 0)) {
        expect_keepalive();
    }
}

display_result_t display_show(const uint8_t *frame, refresh_reason_t why)
{
    display_result_t result;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (why != REFRESH_FOR_CLEAN && s_shown_is_on_panel && memcmp(s_shown, frame, sizeof s_shown) == 0) {
        result = DISPLAY_UNCHANGED;
    } else {
        esp_err_t err = ESP_OK;
        if (refresh_panel(frame, why, &err) == REFRESH_NONE) {
            result = DISPLAY_DEFERRED;
        } else if (err != ESP_OK) {
            s_shown_is_on_panel = false;
            result = DISPLAY_FAILED;
        } else {
            memcpy(s_shown, frame, sizeof s_shown);
            s_shown_is_on_panel = true;
            s_shown_is_a_frame = true;
            result = DISPLAY_SHOWN;
        }
    }
    xSemaphoreGive(s_lock);
    return result;
}

uint32_t display_wait_ms(refresh_reason_t why)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    uint32_t wait_ms = refresh_policy_wait_ms(&s_policy, &s_cfg, why, now_ms());
    xSemaphoreGive(s_lock);
    return wait_ms;
}

const uint8_t *display_shown_frame(void)
{
    return s_shown;
}
