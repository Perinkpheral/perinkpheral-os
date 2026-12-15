# 0016. Panel bytes over SPI2 with DMA, CS held over each transfer

- Date: 2026-12-15
- Status: accepted

## Context

The panel driver clocked every byte out by hand through the GPIO registers, with CS low
for one byte and high after it. A byte took about 8 us, so a full refresh (the frame into
RAM 0x24 and 0x26) kept the CPU busy for about 0.24 s and a large partial refresh for
about 0.1 s. During that time the main event loop, the network and the application did
not run on the CPU.

Per-byte CS was a recorded constraint: on the bench in 2026-11, CS held low over DMA
blocks of 4000 bytes hung BUSY for more than 30 s and greyed the image
(`hardware/README.md`, pitfall 1). Its cause was not established. GxEPD2 holds CS over
the block on the same controller (GDEY042T81, SSD1683).

The question: can the frame go out without the CPU, and does block CS still fail?

## Decision

- The main firmware sends the panel's commands and frames over SPI2 through the GPIO
  matrix (MOSI GPIO18, SCLK GPIO19, CS GPIO17, no MISO) at 10 MHz, mode 0, one clock of
  CS setup and hold, half duplex, DMA. CS is low over each transfer. `CONFIG_EPD_SPI_DMA`
  in `firmware/components/epd/Kconfig`, off by default and on in
  `firmware/sdkconfig.defaults`.
- Transfers of up to 4 bytes (commands and their parameters) go as polling transactions;
  longer ones through DMA while the task sleeps.
- A partial window is widened to whole rows, so that it lies contiguously in the frame
  and goes in one transfer. Outside the change the frame equals both controller RAMs,
  so the wider window changes no pixel.
- The lines are connected to SPI2 only from `stay_up()` to `deep_sleep()`, while light
  sleep is held off by the `panel` lock. Between shows they are on the GPIO registers at
  CS high and SCLK low. Without that lock the driver clocks by hand.
- A failed SPI2 transaction fails the show: the controller is reset and sent to sleep,
  and `display.c` treats the panel content as unknown.
- Recovery keeps the hand-clocked driver with per-byte CS: it is the way back from a bad
  main image and is replaced only over USB. The main firmware falls back to it when SPI2
  cannot be set up.

## Evidence

Measured on the owner's device (XIAO ESP32-C6, Waveshare 4.2" V2), ESP-IDF v5.5.5,
2026-12-15, with transfer and BUSY times logged by temporary instrumentation:

| Transfer | By hand | SPI2, 4 MHz | SPI2, 10 MHz |
| --- | --- | --- | --- |
| Frame, one RAM (15000 bytes) | about 120 ms | 30.1 ms | 12.2 ms |
| Full refresh, both RAMs | about 240 ms | 60 ms | 24 ms |
| Partial window, 12-13 KB | about 100 ms | 36-38 ms (row by row) | 10.5 ms (one transfer) |

- Stress with injected presses at 10 MHz: 186 partial refreshes, all 410 ms of BUSY;
  13 full (fast) refreshes, all 1660 ms of BUSY; no BUSY timeout. The owner saw no grey
  background after the run and no difference from 0.4.1 under the same light.
- Whole refreshes with the display log at information level: fast full 2.0 s, partial of
  12 KB 0.43 s, 0.62 s with its reset (by hand on 2026-11-12: fast full 2.2 s, whole
  frame partial 0.53 s).
- Power, `CONFIG_PM_PROFILING`, 300 s on battery with a refresh every 30 s: light sleep
  64 % of the time, 1691 light sleeps, 14 rejected; `spi_master` lock 0.1 s over 12
  acquisitions, never held at a dump; `panel` lock 23.9 s (BUSY waits and 1.5 s awake
  after each partial refresh, as in 0.4.1); `wifi` 46.4 s.
- CPU time per refresh over SPI2 is an estimate, not a measurement: about 30 polling
  transactions of 10-20 us each and two DMA transfers, under 1 ms per full refresh.
- Not measured: battery life, current, long-term ghosting over days, temperatures other
  than room temperature.

Alternatives tried or examined:

- The CPU's dedicated GPIO (CSR writes instead of GPIO register writes), still
  hand-clocked with per-byte CS: built and run on the device with a clean image; it
  keeps the CPU busy, about 2 us a byte estimated. Superseded by SPI2.
- SPI2 with one transaction per byte (hardware CS per byte): estimated 1.5-2.5 us a
  byte of CPU for register accesses; no CPU saving.
- Segmented-configure transfers (`SOC_SPI_SCT_SUPPORTED`, `esp_private/spi_master_internal.h`):
  CS toggled by the hardware per segment, but the driver prepares a 60-byte
  configuration buffer per one-byte segment, about 900 KB for a frame; rejected.

## Consequences

- About 0.2 s less CPU per full refresh and up to 0.1 s per partial; the transfer no
  longer blocks other tasks.
- `epd` requires `esp_driver_spi`; SPI2 is taken by the panel.
- Small windows send more bytes (whole rows): under 1 ms at 10 MHz.
- `hardware/README.md`, `AGENTS.md`, `docs/specification.md` and the rule in `CLAUDE.md`
  describe both transports.
- Outstanding: a run of several days on battery; a cold-room check.

## Reopen when

- BUSY timeouts or a greying image appear with SPI2: build with `CONFIG_EPD_SPI_DMA=n`
  and record the conditions.
- The wiring, the panel module or the ESP-IDF SPI master driver changes.
