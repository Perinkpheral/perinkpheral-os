/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "epd.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_rom_gpio.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/gpio_ll.h"
#include "sdkconfig.h"
#include "soc/gpio_sig_map.h"
#include "soc/gpio_struct.h"
#include "soc/spi_periph.h"

/* Sequences follow waveshareteam/e-Paper, epd4in2_V2 (Init, Init_Fast, Display_Base,
 * Display_Fast, Display_Partial, PartialDisplay), byte for byte. See hardware/README.md for what
 * happens when they are changed. */

static const char *TAG = "epd";

/* SSD1683 commands, named as in its datasheet. */
enum {
    CMD_DEEP_SLEEP = 0x10,
    CMD_DATA_ENTRY_MODE = 0x11,
    CMD_SOFT_RESET = 0x12,
    CMD_WRITE_TEMPERATURE = 0x1A,
    CMD_ACTIVATE = 0x20, /* master activation: runs the update sequence */
    CMD_UPDATE_CONTROL_1 = 0x21,
    CMD_UPDATE_CONTROL_2 = 0x22, /* which sequence the activation runs */
    CMD_WRITE_RAM = 0x24,
    CMD_WRITE_RAM_PREVIOUS = 0x26, /* the frame a partial refresh starts from */
    CMD_BORDER_WAVEFORM = 0x3C,
    CMD_RAM_X_RANGE = 0x44,
    CMD_RAM_Y_RANGE = 0x45,
    CMD_RAM_X_COUNTER = 0x4E,
    CMD_RAM_Y_COUNTER = 0x4F,
};

/* Values from Waveshare's code for the 4.2" V2. */
#define ENTRY_X_AND_Y_UP       0x03
#define SLEEP_KEEPING_RAM      0x01 /* deep sleep mode 1 */
#define UPDATE_1_FULL          0x40 /* with a second byte of 0x00 */
#define UPDATE_1_PARTIAL       0x00
#define UPDATE_1_SECOND        0x00
#define BORDER_FOR_FULL        0x05
#define BORDER_FOR_PARTIAL     0x80
#define TEMPERATURE_FOR_FAST   0x6E /* selects the waveform of a warmer panel, the shorter one */
#define SEQUENCE_LOAD_WAVEFORM 0x91
#define SEQUENCE_FULL          0xF7
#define SEQUENCE_FULL_FAST     0xC7
#define SEQUENCE_PARTIAL       0xFF

#define BUSY_INIT_MS    1000
#define BUSY_FULL_MS    4000
#define BUSY_PARTIAL_MS 3000

static epd_config_t s_cfg;
static bool         s_ready;
/* Out of deep sleep and set up for partial refreshes: the next one needs no reset. The
 * controller turns the panel voltages off at the end of every refresh, awake or not. */
static bool s_is_awake;

/* Two ways to send bytes. Both are what a mode 0 SPI master sends: data bit set while the clock
 * is low and taken on its rise.
 *
 * SPI2 with DMA (CONFIG_EPD_SPI_DMA, main firmware): MOSI, SCLK and CS through the GPIO matrix,
 * CS low over each transfer, a frame of 15000 bytes in 12 ms at 10 MHz while the task sleeps.
 * The lines are connected to SPI2 only while light sleep is held off (stay_up() to deep_sleep());
 * between shows they are on the GPIO registers at CS high and SCLK low, whatever SPI2 keeps
 * through light sleep. docs/decisions/0016-panel-spi-dma.md.
 *
 * By hand through the GPIO registers (recovery, and where SPI2 cannot be used): CS low for one
 * byte and high after it, about 8 us a byte. A wait is twelve nop instructions, written out and
 * not looped: 75 ns at 160 MHz, longer at a lower clock. */
#ifdef CONFIG_EPD_SPI_DMA
#define EPD_SPI_DMA 1
#else
#define EPD_SPI_DMA 0
#endif
#ifdef CONFIG_EPD_QUIET_GAP
#define EPD_QUIET_GAP 1
#else
#define EPD_QUIET_GAP 0
#endif

#define EMPTY_INSTRUCTION() __asm__ __volatile__("nop")

static inline __attribute__((always_inline)) void short_delay(void)
{
    EMPTY_INSTRUCTION();
    EMPTY_INSTRUCTION();
    EMPTY_INSTRUCTION();
    EMPTY_INSTRUCTION();
    EMPTY_INSTRUCTION();
    EMPTY_INSTRUCTION();
    EMPTY_INSTRUCTION();
    EMPTY_INSTRUCTION();
    EMPTY_INSTRUCTION();
    EMPTY_INSTRUCTION();
    EMPTY_INSTRUCTION();
    EMPTY_INSTRUCTION();
}

static inline __attribute__((always_inline)) void set_pin(int gpio, int level)
{
    gpio_ll_set_level(&GPIO, (uint32_t)gpio, (uint32_t)level);
}

/* CS low, one byte, CS high. */
static void tx_registers(const uint8_t *d, size_t n)
{
    const int cs = s_cfg.cs_gpio, clock = s_cfg.sclk_gpio, mosi = s_cfg.mosi_gpio;
    for (size_t i = 0; i < n; i++) {
        uint8_t byte = d[i];
        set_pin(cs, 0);
        for (int bit = 7; bit >= 0; bit--) {
            set_pin(mosi, byte >> bit & 1);
            short_delay();
            set_pin(clock, 1);
            short_delay();
            set_pin(clock, 0);
        }
        short_delay();
        set_pin(cs, 1);
        /* CS stays high for four waits between bytes. */
        short_delay();
        short_delay();
        short_delay();
        short_delay();
    }
}

/* Waveshare's Raspberry Pi driver runs the panel at 10 MHz; the controller takes writes up to
 * 20 MHz. */
#define SPI_CLOCK_HZ    (10 * 1000 * 1000)
/* One clock of CS before the first bit and after the last: 100 ns, the controller asks 60. */
#define SPI_CS_CLOCKS   1
/* Up to this many bytes go in the transaction itself, without DMA, the task waiting. */
#define SPI_SMALL_BYTES 4

enum { LINE_MOSI, LINE_SCLK, LINE_CS, LINE_COUNT };

static spi_device_handle_t s_spi;
static uint32_t            s_line_signals[LINE_COUNT];
static bool                s_is_routed;
/* The first failure of SPI2 since the show began; the show reports it. */
static esp_err_t s_tx_err;

static const spi_bus_config_t SPI_BUS = {
    .miso_io_num = -1,
    .quadwp_io_num = -1,
    .quadhd_io_num = -1,
    .max_transfer_sz = EPD_COLUMNS * EPD_H,
};

/* Sets up SPI2 for the panel. On failure nothing of it is kept and the lines stay on the GPIO
 * registers, which epd_init() sets up after this. */
static esp_err_t spi_create(void)
{
    spi_bus_config_t bus = SPI_BUS;
    bus.mosi_io_num = s_cfg.mosi_gpio;
    bus.sclk_io_num = s_cfg.sclk_gpio;
    esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        return err;
    }
    const spi_device_interface_config_t device = {
        .mode = 0,
        .clock_speed_hz = SPI_CLOCK_HZ,
        .cs_ena_pretrans = SPI_CS_CLOCKS,
        .cs_ena_posttrans = SPI_CS_CLOCKS,
        .spics_io_num = s_cfg.cs_gpio,
        .queue_size = 1,
        .flags = SPI_DEVICE_HALFDUPLEX,
    };
    err = spi_bus_add_device(SPI2_HOST, &device, &s_spi);
    if (err != ESP_OK) {
        s_spi = NULL;
        spi_bus_free(SPI2_HOST);
        return err;
    }
    s_line_signals[LINE_MOSI] = spi_periph_signal[SPI2_HOST].spid_out;
    s_line_signals[LINE_SCLK] = spi_periph_signal[SPI2_HOST].spiclk_out;
    /* The first device on the bus has CS 0. */
    s_line_signals[LINE_CS] = spi_periph_signal[SPI2_HOST].spics_out[0];
    return ESP_OK;
}

static int line_gpio(int line)
{
    return line == LINE_MOSI ? s_cfg.mosi_gpio : line == LINE_SCLK ? s_cfg.sclk_gpio : s_cfg.cs_gpio;
}

/* Connects the lines to SPI2, whose idle levels are those of the GPIO registers: CS high, SCLK
 * low. */
static void lines_route(void)
{
    if (s_spi == NULL || s_is_routed) {
        return;
    }
    for (int line = 0; line < LINE_COUNT; line++) {
        esp_rom_gpio_connect_out_signal((uint32_t)line_gpio(line), s_line_signals[line], false, false);
    }
    s_is_routed = true;
}

static void lines_release(void)
{
    if (!s_is_routed) {
        return;
    }
    for (int line = 0; line < LINE_COUNT; line++) {
        esp_rom_gpio_connect_out_signal((uint32_t)line_gpio(line), SIG_GPIO_OUT_IDX, false, false);
    }
    s_is_routed = false;
}

static void tx_spi(const uint8_t *d, size_t n)
{
    /* The first failure lost the show: the rest of its bytes would go to a controller that is
     * not listening. finish() resets it. */
    if (s_tx_err != ESP_OK) {
        return;
    }
    spi_transaction_t transfer = { .length = n * 8 };
    esp_err_t         err;
    if (n <= SPI_SMALL_BYTES) {
        transfer.flags = SPI_TRANS_USE_TXDATA;
        for (size_t i = 0; i < n; i++) {
            transfer.tx_data[i] = d[i];
        }
        err = spi_device_polling_transmit(s_spi, &transfer);
    } else {
        transfer.tx_buffer = d;
        err = spi_device_transmit(s_spi, &transfer);
    }
    if (err != ESP_OK && s_tx_err == ESP_OK) {
        ESP_LOGW(TAG, "SPI2 transfer of %u bytes: %s", (unsigned)n, esp_err_to_name(err));
        s_tx_err = err;
    }
}

static void tx(const uint8_t *d, size_t n)
{
    if (s_is_routed) {
        tx_spi(d, n);
    } else {
        tx_registers(d, n);
    }
}

static void cmd(uint8_t c)
{
    gpio_set_level(s_cfg.dc_gpio, 0);
    tx(&c, 1);
}

static void data(uint8_t v)
{
    gpio_set_level(s_cfg.dc_gpio, 1);
    tx(&v, 1);
}

/* When the controller last worked: the end of a BUSY wait or the deep sleep command. The next
 * reset pulse comes at least WAVESHARE_GAP_US later, the time Waveshare's code leaves between the
 * end of a refresh and its next reset (100 ms after the sleep command, 100 ms before the pulse):
 * the panel voltages may still be discharging after a refresh (SSD1683 datasheet, EOPT note).
 * Set at start, as nothing is known of the controller then. docs/decisions/0019-panel-waits.md. */
#define WAVESHARE_GAP_US 200000
static int64_t s_worked_at_us;

/* BUSY is high while the controller works and stays high for good in deep sleep, so every wait
 * is bounded. */
static bool wait_busy(const char *what, int timeout_ms)
{
    /* A failed transfer already decided the show; waiting would only delay the reset. */
    if (s_tx_err != ESP_OK) {
        return false;
    }
    int ms = 0;
    /* Two ticks are at least 1 ms; one may be no time at all, and BUSY read before it rises reads
     * as a finished refresh. */
    vTaskDelay(2);
    while (gpio_get_level(s_cfg.busy_gpio) == 1) {
        vTaskDelay(pdMS_TO_TICKS(10));
        ms += 10;
        if (ms > timeout_ms) {
            ESP_LOGW(TAG, "%s: BUSY still high after %d ms", what, timeout_ms);
            s_worked_at_us = esp_timer_get_time();
            return false;
        }
    }
    s_worked_at_us = esp_timer_get_time();
    ESP_LOGD(TAG, "%s: busy %d ms", what, ms);
    return true;
}

/* Waveshare's reset: high, low for 2 ms, high. The low part must not be longer: the module's
 * circuit takes a longer one as "power off" and the panel then does not answer. A scheduler
 * delay is at least the requested time (20 ms while the flash is being erased), so this one is
 * counted with nothing else running. */
#define RESET_LOW_US             2000
#define WAVESHARE_HIGH_BEFORE_MS 100
#define WAVESHARE_HIGH_AFTER_MS  100
/* CONFIG_EPD_QUIET_GAP: RST high at least this long before the pulse, so that the module's
 * circuit powers the controller first (GxEPD2: "at least delay(2)", it waits 10), and this long
 * after it before BUSY is read (the datasheet's power-on wait; BUSY then says when the controller
 * is ready). */
#define QUIET_HIGH_BEFORE_MS     10
#define QUIET_HIGH_AFTER_MS      10

static int quiet_wait_ms(void)
{
    int64_t left_us = s_worked_at_us + WAVESHARE_GAP_US - esp_timer_get_time();
    int     left_ms = left_us > 0 ? (int)((left_us + 999) / 1000) : 0;
    return left_ms > QUIET_HIGH_BEFORE_MS ? left_ms : QUIET_HIGH_BEFORE_MS;
}

static void hw_reset(void)
{
    static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
    gpio_set_level(s_cfg.rst_gpio, 1);
    vTaskDelay(pdMS_TO_TICKS(EPD_QUIET_GAP ? quiet_wait_ms() : WAVESHARE_HIGH_BEFORE_MS));
    portENTER_CRITICAL(&lock);
    set_pin(s_cfg.rst_gpio, 0);
    esp_rom_delay_us(RESET_LOW_US);
    set_pin(s_cfg.rst_gpio, 1);
    portEXIT_CRITICAL(&lock);
    vTaskDelay(pdMS_TO_TICKS(EPD_QUIET_GAP ? QUIET_HIGH_AFTER_MS : WAVESHARE_HIGH_AFTER_MS));
    wait_busy("hw reset", BUSY_INIT_MS);
}

static const frame_box_t WHOLE_FRAME = EPD_WHOLE_FRAME;

/* Sets where the following bytes go; the controller counts X in bytes. */
static void set_window(const frame_box_t *window)
{
    int last_column = window->column + window->columns - 1;
    int last_row = window->row + window->rows - 1;
    cmd(CMD_DATA_ENTRY_MODE);
    data(ENTRY_X_AND_Y_UP);
    cmd(CMD_RAM_X_RANGE);
    data(window->column);
    data(last_column);
    cmd(CMD_RAM_Y_RANGE);
    data(window->row & 0xFF);
    data(window->row >> 8);
    data(last_row & 0xFF);
    data(last_row >> 8);
    cmd(CMD_RAM_X_COUNTER);
    data(window->column);
    cmd(CMD_RAM_Y_COUNTER);
    data(window->row & 0xFF);
    data(window->row >> 8);
}

/* Writes the rows of the window, each from its first byte to its last. Whole rows lie one after
 * another in the frame and go in one transfer. */
static void write_ram(uint8_t reg, const uint8_t *fb, const frame_box_t *window)
{
    cmd(reg);
    gpio_set_level(s_cfg.dc_gpio, 1);
    if (window->columns == EPD_COLUMNS) {
        tx(fb + window->row * EPD_COLUMNS, (size_t)(EPD_COLUMNS * window->rows));
        return;
    }
    for (int row = window->row; row < window->row + window->rows; row++) {
        tx(fb + row * EPD_COLUMNS + window->column, (size_t)window->columns);
    }
}

static bool is_inside_frame(const frame_box_t *window)
{
    return window->column >= 0 && window->row >= 0 && window->columns > 0 && window->rows > 0 &&
           window->column + window->columns <= EPD_COLUMNS && window->row + window->rows <= EPD_H;
}

/* Keeps the chip out of light sleep from the first byte of a show until the controller was sent
 * to sleep. The waits in between are long enough for the chip to doze off, and nothing may move
 * on the panel lines then. */
static esp_pm_lock_handle_t s_stay_up;
static bool                 s_stays_up;
/* Light sleep is held off during a show: the lock exists, or power management is off. */
static bool s_sleep_is_held;

static void stay_up(void)
{
    if (!s_stays_up && s_stay_up != NULL) {
        esp_pm_lock_acquire(s_stay_up);
        s_stays_up = true;
    }
    if (s_sleep_is_held) {
        lines_route();
    }
}

#define WAVESHARE_SLEEP_MS 100

static void deep_sleep(void)
{
    cmd(CMD_DEEP_SLEEP);
    data(SLEEP_KEEPING_RAM);
    /* The datasheet asks for no wait after the command; Waveshare's 100 ms are kept by the gap
     * before the next reset pulse instead (quiet_wait_ms()). */
    s_worked_at_us = esp_timer_get_time();
    if (!EPD_QUIET_GAP) {
        vTaskDelay(pdMS_TO_TICKS(WAVESHARE_SLEEP_MS));
    }
    s_is_awake = false;
    lines_release();
    if (s_stays_up) {
        esp_pm_lock_release(s_stay_up);
        s_stays_up = false;
    }
}

static esp_err_t finish(const char *what, int timeout_ms, bool stays_awake)
{
    if (s_tx_err != ESP_OK) {
        /* The controller got part of a sequence: it is reset and sent to sleep, and the caller
         * learns that the panel content is unknown. The error is cleared first, so the reset and
         * the sleep command themselves go out. */
        esp_err_t err = s_tx_err;
        s_tx_err = ESP_OK;
        /* The activation may have gone through: the gap is counted from now. */
        s_worked_at_us = esp_timer_get_time();
        hw_reset();
        deep_sleep();
        return err;
    }
    bool released = wait_busy(what, timeout_ms);
    if (!released) {
        hw_reset();
        deep_sleep();
        return ESP_ERR_TIMEOUT;
    }
    if (stays_awake) {
        s_is_awake = true;
    } else {
        deep_sleep();
    }
    return ESP_OK;
}

void epd_sleep(void)
{
    if (s_ready && s_is_awake) {
        deep_sleep();
    }
}

esp_err_t epd_init(const epd_config_t *cfg)
{
    s_cfg = *cfg;
    s_worked_at_us = esp_timer_get_time();

    /* SPI2 first: the GPIO set-up below then takes the lines back to the GPIO registers, where
     * they stay until the first show. */
    if (EPD_SPI_DMA) {
        esp_err_t spi_err = spi_create();
        if (spi_err != ESP_OK) {
            ESP_LOGW(TAG, "SPI2: %s; bytes go by hand", esp_err_to_name(spi_err));
        }
    }

    /* Levels first: a line that becomes an output shows its register at once, and a brief RST low
     * would wake a sleeping panel. */
    gpio_set_level(cfg->cs_gpio, 1);
    gpio_set_level(cfg->rst_gpio, 1);
    gpio_set_level(cfg->sclk_gpio, 0);
    const int     outputs[] = { cfg->dc_gpio, cfg->rst_gpio, cfg->cs_gpio, cfg->sclk_gpio, cfg->mosi_gpio };
    gpio_config_t out = { .mode = GPIO_MODE_OUTPUT };
    for (size_t i = 0; i < sizeof outputs / sizeof outputs[0]; i++) {
        out.pin_bit_mask |= 1ULL << outputs[i];
    }
    esp_err_t err = gpio_config(&out);
    if (err != ESP_OK) {
        return err;
    }
    /* In light sleep the chip releases every line without gpio_sleep_sel_dis(): these keep their
     * levels, RST above all. */
    for (size_t i = 0; i < sizeof outputs / sizeof outputs[0]; i++) {
        gpio_sleep_sel_dis(outputs[i]);
    }
    gpio_sleep_sel_dis(cfg->busy_gpio);
    err = esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "panel", &s_stay_up);
    s_sleep_is_held = err == ESP_OK || err == ESP_ERR_NOT_SUPPORTED;
    if (!s_sleep_is_held) {
        /* The chip may doze off in a show: the lines stay on the GPIO registers. */
        ESP_LOGW(TAG, "no lock against light sleep: %s; bytes go by hand", esp_err_to_name(err));
        s_stay_up = NULL;
    }

    gpio_config_t in = {
        .pin_bit_mask = 1ULL << cfg->busy_gpio,
        .mode = GPIO_MODE_INPUT,
    };
    err = gpio_config(&in);
    if (err != ESP_OK) {
        return err;
    }
    s_ready = true;
    ESP_LOGI(TAG, "SSD1683 %dx%d, %s", EPD_W, EPD_H, s_spi != NULL && s_sleep_is_held ? "SPI2" : "by hand");
    return ESP_OK;
}

esp_err_t epd_show_full(const uint8_t *fb, bool is_fast)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    stay_up();
    s_tx_err = ESP_OK;
    hw_reset();
    cmd(CMD_SOFT_RESET);
    wait_busy("sw reset", BUSY_INIT_MS);
    cmd(CMD_UPDATE_CONTROL_1);
    data(UPDATE_1_FULL);
    data(UPDATE_1_SECOND);
    cmd(CMD_BORDER_WAVEFORM);
    data(BORDER_FOR_FULL);
    if (is_fast) {
        /* Init_Fast, 1.5 s: the waveform of a warmer panel, a shorter one. */
        cmd(CMD_WRITE_TEMPERATURE);
        data(TEMPERATURE_FOR_FAST);
        cmd(CMD_UPDATE_CONTROL_2);
        data(SEQUENCE_LOAD_WAVEFORM);
        cmd(CMD_ACTIVATE);
        wait_busy("fast waveform", BUSY_INIT_MS);
    }
    set_window(&WHOLE_FRAME);
    wait_busy("init", BUSY_INIT_MS);

    write_ram(CMD_WRITE_RAM, fb, &WHOLE_FRAME);
    write_ram(CMD_WRITE_RAM_PREVIOUS, fb, &WHOLE_FRAME);
    cmd(CMD_UPDATE_CONTROL_2);
    data(is_fast ? SEQUENCE_FULL_FAST : SEQUENCE_FULL);
    cmd(CMD_ACTIVATE);
    return finish("full refresh", BUSY_FULL_MS, false);
}

esp_err_t epd_show_partial(const uint8_t *fb, const frame_box_t *window, bool stays_awake)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!is_inside_frame(window)) {
        return ESP_ERR_INVALID_ARG;
    }
    stay_up();
    s_tx_err = ESP_OK;
    if (!s_is_awake) {
        hw_reset();
    }
    cmd(CMD_BORDER_WAVEFORM);
    data(BORDER_FOR_PARTIAL);
    cmd(CMD_UPDATE_CONTROL_1);
    data(UPDATE_1_PARTIAL);
    data(UPDATE_1_SECOND);
    cmd(CMD_BORDER_WAVEFORM);
    data(BORDER_FOR_PARTIAL);
    /* Over SPI2 the window is widened to whole rows: they go in one DMA transfer. Outside the
     * change the frame equals both RAMs of the controller, so the wider window changes no
     * pixel. */
    frame_box_t sent = *window;
    if (s_is_routed) {
        sent.column = 0;
        sent.columns = EPD_COLUMNS;
    }
    set_window(&sent);

    write_ram(CMD_WRITE_RAM, fb, &sent);
    cmd(CMD_UPDATE_CONTROL_2);
    data(SEQUENCE_PARTIAL);
    cmd(CMD_ACTIVATE);
    return finish("partial refresh", BUSY_PARTIAL_MS, stays_awake);
}
