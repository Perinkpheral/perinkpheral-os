# 0019. Panel reset and sleep waits counted from the controller's last work

- Date: 2026-12-16
- Status: proposed; the owner's look at the panel after the bench run is pending

## Context

A refresh for data starts from deep sleep. The driver followed Waveshare's
`epd4in2_V2` waits: RST high 100 ms, low 2 ms, high 100 ms, then BUSY; 100 ms after the
deep sleep command. Of about 0.73 s awake for one partial refresh, 0.3 s were these
fixed waits, with light sleep held off by the `panel` lock.

The waits were kept as Waveshare's to protect the panel. The question: which of them
protect the panel, and which can be shorter without risk to it.

## Sources

| Source | What it says |
|---|---|
| SSD1683 datasheet Rev 1.0 (Solomon Systech, Jan 2021), command 0x10, p. 25 | "After this command initiated, the chip will enter Deep Sleep Mode, BUSY pad will keep output high." Exit by HW reset. No wait after the command. |
| Same, command 0x22, p. 29 | Every display sequence the driver uses (0xF7, 0xC7, 0xFF) ends with "Disable Analog" and "Disable OSC": the controller turns the panel voltages off before BUSY falls. |
| Same, command 0x20, p. 28 | "User should not interrupt this operation to avoid corruption of panel images." |
| Same, BUSY pin, p. 8 | "When Busy is High, the operation of the chip should not be interrupted, and command should not be sent." |
| Same, LUT note 7 (EOPT), p. 15 | With EOPT 0x22 "VCOM and HV power will be discharged in a sequence"; with 0x07 VCOM and VGL float, "Please wait until the system completely discharge before next operation." No duration given. EOPT is in the panel's OTP and this wiring cannot read it. |
| Same, section 9, pp. 41-42 | Reference flow: supply VCI, wait 10 ms; HW reset; SW reset 0x12, wait 10 ms; ...; drive, wait BUSY low; deep sleep 0x10. No other waits. |
| Same, section 12, p. 45 | AC timing covers SPI only; no RES# timing. |
| Waveshare `EPD_4in2_V2.c` / `epd4in2_V2.cpp` | Reset 100 / 2 / 100 ms in both; sleep wait 200 ms in C, 100 ms in Arduino; BUSY polled every 10 ms in C, without a pause in Arduino. |
| Waveshare 4.2" manual, precautions | Damage comes from "a high voltage state for a long time": sleep or power off after a refresh. Also: full refresh after several partial ones, refresh interval at least 180 s. Nothing on reset or sleep waits. |
| Good Display usage guidelines | Deep sleep between updates, full update after every 5 partial ones, 180 s interval, storage. Nothing on reset or sleep waits. |
| GxEPD2 `GxEPD2_420_GDEY042T81` and `GxEPD2_EPD::_reset` | RST high 10 ms ("NEEDED for Waveshare 'clever' reset circuit, at least delay(2)"), low 10 ms by default (README: 2 ms for Waveshare boards), high 10 ms. Nothing waited after 0x10 0x01. Version 1.4.0: "changed the delay after reset to 10ms ... instead of 200ms". |

## Findings

- The panel voltages are off when BUSY falls: the controller turns them off itself at
  the end of every sequence the driver runs. The waits after a refresh do not shorten
  the time under high voltage, which is the damage the vendors name.
- The deep sleep command needs no wait (datasheet, 0x10 and section 9).
- RES# has no timing in the datasheet. The 2 ms low is a limit of the module's reset
  circuit, which takes a longer low as power off (`hardware/README.md`). The circuit
  needs RST high before the pulse (GxEPD2: at least 2 ms).
- After the pulse the driver waits for BUSY, then for BUSY after the SW reset: the
  controller is not sent commands before it is ready.
- Open: the discharge after a refresh with EOPT 0x07 has no stated duration. Waveshare's
  sequence leaves at least 200 ms between the end of a refresh and the next reset pulse
  (100 ms after 0x10, 100 ms before the pulse).
- Light sleep during BUSY ([0017](0017-idle-power.md)) stays rejected: a glitch on a line
  while the waveform runs is the interruption the datasheet warns about.

## Decision

`CONFIG_EPD_QUIET_GAP` in `firmware/components/epd/Kconfig`, off by default and on in
`firmware/sdkconfig.defaults`:

- The driver records when the controller last worked: the end of every BUSY wait,
  timed out or not, the deep sleep command, and a failed SPI2 show.
- The reset pulse comes at least 200 ms after that time, and at least 10 ms after RST
  went high. The gap Waveshare's sequence leaves is kept in every case.
- The low part stays 2 ms, counted with interrupts off.
- BUSY is read 10 ms after the pulse, as before bounded at 1 s.
- Nothing is waited after the deep sleep command.
- The command sequence, the waveforms and the BUSY bounds do not change.

Recovery keeps Waveshare's waits: the option is off there.

## Effect

| Case | Before | After |
|---|---|---|
| Refresh for data, 10 s or more after the previous one | 100 + 100 ms around the pulse, 100 ms after sleep | 10 + 10 ms, none after sleep: about 0.28 s less awake |
| Refresh within 200 ms of the controller's last work (a press right after a refresh) | as above | the pulse waits out the 200 ms gap: about the same as before |
| First reset after start | 100 ms before the pulse | 200 ms before the pulse |

## Bench run, 2026-12-16

The same device, the same main firmware built twice (`CONFIG_EPD_QUIET_GAP` off and
on), flashed into `ota_0`; presses injected over the USB console in the menu; refresh
times from the `display` log (the whole show, from the reset to the end of the BUSY
wait, and the sleep command where it follows). Fast full refresh on.

| Case | Waveshare waits | Quiet gap |
|---|---|---|
| Partial, panel awake (presses 0.8 s apart), median | 416 ms (n=31) | 416 ms (n=102) |
| Partial from deep sleep (presses 3 s apart), median | 619 ms (n=30) | 439 ms (n=106) |
| Partial 1.5-1.75 s after the previous one, inside the 200 ms gap, median | 619 ms (n=31) | 440 ms (n=104); 28 of them 500-614 ms, waiting out the gap |
| Fast full refresh (scene changes), median | 2006 ms (n=14) | 1726 ms (n=50) |

- No `BUSY still high`, no failed refresh, no SPI2 warning in either run; 375 refreshes
  with the quiet gap.
- The full refresh includes the sleep command: 280 ms shorter. A partial from sleep is
  180 ms shorter, and its sleep 1.5 s later no longer adds 100 ms.

Still open before `main`:

- The owner's look at the panel: no grey or faded image, no residue beyond what the
  same count of partial refreshes left before.
- Refreshes for data, which sleep at once, over a longer run.

The checks for any later run:

- Hundreds of partial refreshes for data and by presses, and full refreshes, as in
  [0016](0016-panel-spi-dma.md).
- Presses right after a refresh, so that resets fall inside the 200 ms gap.
- Pass: no BUSY timeout in the log, no grey or faded image, no residue beyond what the
  same count of partial refreshes left before.
- A failure is a reason to set `CONFIG_EPD_QUIET_GAP=n`.
