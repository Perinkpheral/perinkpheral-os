# 0017. Less awake time while power saving: the panel after data, the idle clock

- Date: 2026-12-15
- Status: accepted

## Context

While power saving, the chip enters light sleep only when no lock holds it awake. Two
sources kept it awake longer than its work needed:

- After every partial refresh the panel stayed out of deep sleep for 1.5 s
  (`PANEL_AWAKE_MS`), and the `panel` lock kept the chip out of light sleep with it. The
  window serves a following press or picture of a row. A data refresh has no follower:
  the next one is at least `refresh_min_data_s` (10 s or more) away.
- The processor ran at 160 MHz whenever it was awake (`min_freq_mhz = 160`), also while
  it only waited: BUSY of the panel, the reset delays, the radio.

Current consumption cannot be measured: the device is in its case.

## Decision

1. A partial refresh for data puts the panel into deep sleep at once
   (`refresh_policy_expects_more()`). Presses, requests and rows keep the 1.5 s window.
2. While power saving and outside the two-minute user-access window, the minimum
   processor frequency is 40 MHz (the crystal). The main event loop and the poller hold
   a `CPU_FREQ_MAX` lock (`power_work_begin()`/`power_work_end()`) while they work and
   release it while they wait for an event or a recheck, and during a panel refresh.
   The radio raises the frequency through the `APB_FREQ_MAX` (80 MHz) lock the ESP-IDF
   Wi-Fi driver holds while it is on. The panel's refresh has no lock of its own and
   runs at the idle frequency: over SPI2 the transfer is DMA and the CPU waits, the
   controller's clock does not depend on the processor's. Without the lock the processor
   does not slow down.
3. Light sleep during BUSY waits is not adopted (see Evidence).

## Evidence

Bench, 2026-12-15, ESP-IDF v5.5.5, owner's device on USB, power saving `always`, the
Clock application with `refresh_min_data_s = 30`, `CONFIG_PM_PROFILING` dumps at 180 s
and 780 s after boot (temporary instrumentation). USB keeps the chip out of light sleep
(`usb_serial_jtag` lock), so the run shows lock and frequency-mode times, not sleep.

The first 780 s after boot, before (main firmware with SPI2) and after this change:

| Measure | Before | After |
| --- | --- | --- |
| `panel` lock | 32.9 s over 15 refreshes, 2.19 s each | 11.3 s over 14 refreshes, 0.81 s each |
| Time at 160 MHz | 780 s | 102 s (13 %) |
| Time at 40 / 80 MHz | - | 635 s (81 %) / 43 s (5 %) |
| Processor busy (`rtos0`) | 62.2 s | 67.0 s |
| `wifi` lock (radio on) | 73.9 s | 104.6 s |

- No error or warning on the console; the panel and the console worked at 40 MHz.
- The radio was on 30 s longer in the run after. One run each does not tell a slower
  network exchange at the lower clock from a slower network; a longer radio time would
  cost more than the slower clock saves. Open: a repeat of the run.

Light sleep during BUSY (study, not built):

- The `panel` lock is a precaution of the first public release; no failure with light
  sleep is recorded. The panel lines keep their levels in light sleep
  (`gpio_sleep_sel_dis`), and the panel sleeps between shows while the chip light-sleeps.
- What it would take: release the lock for the waits (BUSY, the 100 ms reset delays, the
  100 ms after `0x10`), give the lines back to the GPIO registers first, poll BUSY at
  about 50 ms instead of 10 ms. A refresh then sends bytes awake and waits asleep.
- Gain after 1 and 2: about 0.8 s per partial and 2.2 s per full refresh move from
  awake at 40 MHz to light sleep. Vendor figures for the board are 3.1 mA in light sleep
  and 30 mA in modem sleep; at one data refresh a minute that is in the order of
  0.1 mA, a few percent of the light-sleep floor.
- Risk: a line that moves while the controller runs its waveform; a panel failure is
  visible only on the panel and needs a bench run with the owner.
- Not worth it now. Reopen with a current measurement.

## Consequences

- The panel's awake window and the chip's awake time after a data refresh are gone.
- A panel refresh runs at the idle frequency. Over SPI2 nothing is lost (DMA, the CPU
  waits); on the hand-clocked fallback the bytes take several times longer while power
  saving - the NOP waits and the driver's code run at a quarter of the speed - still
  within the controller's timings.
- Code that runs outside the main event loop and the poller runs at 40 MHz while power
  saving: the button task, timers, Wi-Fi tasks (80 MHz with the radio).
- Host tests: `test_refresh_policy`, `test_display`, `test_power`.

## Reopen when

- A current measurement is available.
- A repeated run shows the radio on longer with the idle clock: then drop decision 2.
- A press or a picture of a row shows a reset delay where it did not before.
- Wi-Fi, TLS or the panel misbehave while power saving.
