# Hardware notes

Bench findings for the panel and the board: the working driver sequence, pitfalls, panel limits and sources. Parts, wiring and assembly are documented on the [Hardware page](https://perinkpheral.dev/hardware). [Print files](https://perinkpheral.dev/hardware/print) come from [step/rev1](step/rev1/); the [exporter](../tools/case/README.md) checks their geometry. The driver is [epd.c](../firmware/components/epd/epd.c).

## What has been verified
- Full refresh: the image settles in a single pass, BUSY releases after 2190 ms.
- Partial refresh of the whole frame (Waveshare Display_Partial): BUSY 410 ms consistently, old digits are erased cleanly.
- Buttons: all four, idle level 1, debounce 20 ms (4 polls of 5 ms each). No false or double triggers were observed during these bench checks, including fast bursts.

## Display driver (SSD1683, working sequence)
The driver follows the initialization and refresh commands in Waveshare's `Arduino/epd4in2_V2` and `RaspberryPi_JetsonNano/c/lib/e-Paper/EPD_4in2_V2.c`. ESP-IDF timing, bounded waits and partial-refresh adaptations are described below.

- SPI mode 0. The datasheet allows writes at 20 MHz and asks for 25 ns per clock half, CS setup and hold 60 ns, CS high 100 ns.
- Main firmware (`CONFIG_EPD_SPI_DMA`): SPI2 through the GPIO matrix at 10 MHz, DMA, CS low over each transfer, one clock (100 ns) of CS setup and hold. A frame of 15000 bytes takes 12 ms; the task sleeps meanwhile. The lines are connected to SPI2 only during a show and are on the GPIO registers between shows ([0016](../docs/decisions/0016-panel-spi-dma.md)).
- Recovery, and main when SPI2 cannot be set up: the bytes clocked out by hand over GPIO, at most about 6 MHz, 75 ns and more to each half of the clock, CS low and high on every byte, as in Waveshare's `EpdIf::SpiTransfer`.
- HW reset: RST 1 (100 ms) -> 0 (2 ms) -> 1 (100 ms), wait for BUSY low. The main firmware (`CONFIG_EPD_QUIET_GAP`) holds RST high until 200 ms have passed since the controller last worked and at least 10 ms, and reads BUSY 10 ms after the pulse ([0019](../docs/decisions/0019-panel-waits.md)). **The low part must really be 2 ms.** The module's reset circuit takes a longer low for "power off": the panel then keeps BUSY high through everything that follows and no refresh happens. A scheduler's delay is "at least" - while the flash is erased (a firmware update) it was about 20 ms - so the firmware counts the 2 ms itself with interrupts off (found 2026-11-12: "Updating in progress" never appeared).
- Init: `0x12` (SW reset, wait for BUSY ~10 ms) -> `0x21 0x40 0x00` -> `0x3C 0x05` -> window `0x11 0x03`, `0x44 0x00 0x31`, `0x45 0x00 0x00 0x2B 0x01`, `0x4E 0x00`, `0x4F 0x00 0x00`.
- Full (Display_Base): the frame into `0x24` and the same frame into `0x26`, then `0x22 0xF7`, `0x20`, wait for BUSY.
- Partial (Display_Partial): HW reset (the firmware skips it for a partial within 1.5 s of the one before, see below) -> `0x3C 0x80` -> `0x21 0x00 0x00` -> `0x3C 0x80` -> window -> the frame into `0x24` only -> `0x22 0xFF`, `0x20`, wait for BUSY. One full refresh is mandatory before the first partial (it puts the "old" frame into 0x26). The number of partial refreshes before a full one is configurable; the default is no periodic full refresh (`refresh_full_every = 255`). Scene changes and the first frame are full; keep-alive defaults to 24 h.
- Partial in a window (PartialDisplay): the same as Display_Partial, with `0x44`/`0x45` set to the window (X in bytes) and `0x4E`/`0x4F` to its corner, and only the window's bytes into `0x24`.
- Measured on 2026-12-16 with `CONFIG_EPD_QUIET_GAP`: partial from deep sleep 0.44 s (0.62 s with Waveshare's waits), fast full 1.73 s (2.01 s), partial while awake 0.42 s either way; 375 refreshes, no BUSY timeout ([0019](../docs/decisions/0019-panel-waits.md)).
- Measured on 2026-12-15 over SPI2 at 10 MHz: a frame 12.2 ms, 13000 bytes 10.5 ms; partial refresh of 12 KB 0.43 s, 0.62 s with its reset; fast full 2.0 s.
- Measured on 2026-11-12 with the bytes clocked out by hand (8 us a byte) and no reset or sleep between partial refreshes that follow within 1.5 s: partial 3744 bytes 0.45 s, 5760 bytes 0.46 s, the whole frame 0.53 s; the first of a row 0.2 s more for its reset. Full 2.7 s; fast full (`0x1A 0x6E`, `0x22 0x91`, then `0x22 0xC7`) 2.2 s.
- Sleep: `0x10 0x01` (deep sleep mode 1, RAM is retained - needed for partial). Waveshare waits 100 ms (Arduino) or 200 ms (C) after it; the datasheet asks for no wait, and the main firmware waits none ([0019](../docs/decisions/0019-panel-waits.md)). Mode 2 (`0x03`) does not retain RAM.
- Frame format: 400x300 -> 50x300 = 15000 bytes, most significant bit on the left, 1 = white, 0 = black.
- BUSY: HIGH = busy. After `0x10` (deep sleep) BUSY stays HIGH forever - it must not be waited on, the only way out of sleep is HW reset. After sleep, image data is ignored until re-initialization.
- Waiting for BUSY is always with a timeout (in the firmware: full 4 s, partial 3 s, other 1 s). A refresh that times out - HW reset and sleep, do not hang; an init's waits go on to the next command.

More modes from the Waveshare code (present in the vendor driver; only the configured fast mode is measured here):
- Fast (1.5 s / 1 s): in init after `0x3C 0x05` -> `0x1A 0x6E` (or `0x5A` for 1 s) -> `0x22 0x91`, `0x20`, wait for BUSY; display - both frames and `0x22 0xC7`. GxEPD2 for the same panel: `0x1A 0x6E` for 2024 panels, `0x64` for 2023; `0x22 0xD7`.
- 4 gray levels: `Init_4Gray` + manual LUT (`0x32`, 227 bytes) + `0x22 0xCF`. Needs a 2-bit frame (two buffers).

`0x22` values per the datasheet (bits: 0x80 clock on, 0x40 analog on, 0x20 load temp, 0x10 load LUT, 0x04 display, 0x02 analog off, 0x01 clock off):
`0xF7` full with temperature read and LUT load; `0xC7` display without LUT load; `0xFF` everything at once (partial in Waveshare); `0x91` load LUT; `0xB1` load temp + LUT; `0xE0`/`0x83` power on/off (GxEPD2); `0xFC` partial in GxEPD2.

Temperature: `0x18` after reset = `0x48` (external sensor, which the module does not have), `0x80` = built-in. Waveshare V2 does not touch this register (it relies on OTP), GxEPD2 sets `0x80`. Datasheet: if the measured temperature falls into none of the OTP ranges, there will be no refresh at all. Fast mode works around this by writing `0x1A` manually.

## Pitfalls (all caught on this bench)
1. CS over the whole data block. Bench finding, 2026-11: with CS held low for the whole frame transfer (DMA blocks of 4000 bytes), the refresh started, but BUSY hung HIGH for >30 s and the image went grey and faded with every run; with CS per byte everything was normal. Not reproduced on 2026-12-15: SPI2 through the GPIO matrix, CS held low over each transfer (whole frames of 15000 bytes), at 4 and 10 MHz, 186 partial refreshes at 410 ms and 13 full refreshes at 1660 ms of BUSY, no timeout, no grey ([0016](../docs/decisions/0016-panel-spi-dma.md)). What broke the earlier setup is not established; GxEPD2 also holds CS over the block on GDEY042T81. A return of the symptom is a reason to set `CONFIG_EPD_SPI_DMA=n`.
2. In ESP-IDF you cannot attach two `spi_bus_add_device` to one CS pin: the second device takes over the GPIO matrix, the first one's CS stops toggling, the display silently stops hearing commands (BUSY 0 everywhere, "no reaction"). One device or manual CS.
3. The default FreeRTOS tick is 100 Hz: `pdMS_TO_TICKS(5) == 0`, a polling task with such a delay does not yield the CPU and hangs everything else (seen as the log cutting off after startup). In `sdkconfig.defaults`: `CONFIG_FREERTOS_HZ=1000`.
4. GPIO16/GPIO17 on the ESP32-C6 are U0TXD/U0RXD, that is, our BUSY and CS. The console must be on USB-JTAG: `CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y`, `CONFIG_ESP_CONSOLE_SECONDARY_NONE=y` (set in `sdkconfig.defaults`). The ROM bootloader still prints the boot log to GPIO16 on every reset (tens of ms) - straight into the display's BUSY output. No panel failure was observed on this bench; keep the USB-JTAG console configuration. The efuse that disables ROM printing is irreversible - do not touch.
5. SPI2 IOMUX assigns CS0 to GPIO16 and MISO to GPIO2, which this assembly uses for BUSY and button 3. The driver connects SPI2 to MOSI, SCLK and CS through the GPIO matrix and uses no MISO. Keep the documented wiring unchanged.
6. Buttons: input without internal pull-up (pull-up on the module), active LOW. GPIO0-2 are the LP group.
7. Not broken out to the header and not to be touched: GPIO9 (BOOT), GPIO15 (LED), GPIO3/GPIO14 (antenna switch: GPIO3=LOW enables the switch, GPIO14 LOW=ceramic, HIGH=U.FL), GPIO12/13 (USB).
8. ESP-IDF SPI: `SPI_TRANS_USE_TXDATA` - up to 4 bytes; with `SPI_DMA_DISABLED` a transaction is up to 64 bytes (enough for byte-by-byte transfer); with DMA the buffers must be in DMA memory, otherwise the driver copies.

## Panel limitations (Waveshare wiki + datasheet)
- The refresh sequences disable the panel voltages when the refresh completes. Firmware then enters deep sleep after a full refresh, or after 1.5 seconds of inactivity following a partial refresh.
- [Waveshare's general guidance](https://www.waveshare.com/wiki/4.2inch_e-Paper_Module_Manual) recommends refresh intervals of at least 180 seconds, with an exception for partial-refresh products. Firmware defaults to 60 seconds between data-driven refreshes, zero additional button delay and a full cleaning refresh 24 hours after the last full refresh. These intervals are configurable.
- Operating temperature 0..50 C, storage -25..70 C, humidity 35-65 %. Not in sunlight and no UV - the particles dry out irreversibly. Clear the screen before long storage.
- This assembly supplies the panel and logic from 3V3. Confirm permitted supply limits against the panel and module specifications before using another supply. Power during refresh 26.4 mW typ., standby < 0.01 µA. Controller logic ~1 mA in operation.
- Do not bend the flex cable toward the front side or perpendicularly; secure it for the duration of development.

## Power
- The device can run on its battery; battery life is not specified in version 1. On battery the 5V pin is empty; 3V3 up to ~700 mA. Battery voltage is not routed to the ADC.
- XIAO ESP32-C6 deep sleep per Seeed data ~15 µA at 3.8 V; light sleep 3.1 mA; modem sleep 30 mA. These are vendor figures; device current has not been measured. Deep-sleep button wake uses ext1 on GPIO0-7 (there is no ext0 on the C6); buttons 1-3 are suitable and button 4 on GPIO21 is not. Main firmware uses light sleep, with all four buttons configured as GPIO wake sources.

## Open questions
- The cause of the BUSY hang with block CS in 2026-11 is not established; block CS works since 2026-12-15 (pitfall 1).
- 4Gray is not tried. Fast mode is measured (2.2 s, above), enabled by default and configurable.

## Sources
- SSD1683 datasheet Rev 1.0 (Solomon Systech, 2021): https://www.laskakit.cz/user/related_files/ssd1683.pdf
- Waveshare, 4.2inch e-Paper Module Manual (V2, precautions, FAQ): https://www.waveshare.com/wiki/4.2inch_e-Paper_Module_Manual
- Waveshare, Arduino V2 driver: https://github.com/waveshareteam/e-Paper/blob/master/Arduino/epd4in2_V2/epd4in2_V2.cpp
- Waveshare, C driver for RPi V2 (Init_Fast, 4Gray, PartialDisplay): https://github.com/waveshareteam/e-Paper/blob/master/RaspberryPi_JetsonNano/c/lib/e-Paper/EPD_4in2_V2.c
- GxEPD2, class GDEY042T81 (SSD1683, timings, fast/partial): https://github.com/ZinggJM/GxEPD2/blob/master/src/gdey/GxEPD2_420_GDEY042T81.cpp
- Seeed, XIAO ESP32-C6 Getting Started (pins, antenna, sleep): https://wiki.seeedstudio.com/xiao_esp32c6_getting_started/
- ESP-IDF 5.5, SPI Master (CS, DMA, polling): https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32c6/api-reference/peripherals/spi_master.html
- ESP-IDF 5.5.5: [UART pins](https://github.com/espressif/esp-idf/blob/v5.5.5/components/soc/esp32c6/include/soc/uart_pins.h) and [SPI pins](https://github.com/espressif/esp-idf/blob/v5.5.5/components/soc/esp32c6/include/soc/spi_pins.h).
