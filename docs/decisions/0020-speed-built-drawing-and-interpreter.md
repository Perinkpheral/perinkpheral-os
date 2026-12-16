# 0020. Drawing, the map and the interpreter built for speed

- Date: 2026-12-16
- Status: accepted

## Context

The firmware is built for size (`CONFIG_COMPILER_OPTIMIZATION_SIZE`, `-Os`). wasm3 was
also kept at `-Os`: an earlier device measurement had `-O2` 7 % faster (359 ms against
385 ms for a loop of arithmetic, memory and calls) and 12.7 KB larger, and its comment
held that flash runs out first. No record showed the main image short of room: the
development image left 95,584 bytes of the 2 MiB `ota_0` slot, a release image built on
2026-12-01 (without development tools) 470,368 bytes.

The question was where a frame's processor time goes and which of the following shortens
it: the flash in QIO instead of DIO, the whole firmware for speed, only the components
that draw and interpret for speed, or the applications built for speed.

## Decision

`gfx`, `map` and `wasm3` are compiled with `-O2` (`target_compile_options` in their
`CMakeLists.txt`); the rest of the firmware and the bootloader stay at `-Os`. Recovery
carries `gfx`, so its drawing is built with `-O2` too; it carries neither `map` nor
`wasm3`.
The flash stays in DIO and applications stay at `-Oz`.

## Evidence

One device: Seeed XIAO ESP32-C6, ESP32-C6FH4 rev v0.2, embedded 4 MB flash with JEDEC ID
`0x464016` (XMC). ESP-IDF v5.5.5, firmware at commit `71baf6c2`, development builds,
written over USB to the bootloader and `ota_0` only. Each configuration was measured once.

### Components for speed

Draw times come from a temporary log of the duration of every `app_on_draw()` call, in
whole milliseconds, added to all three builds and not committed. Applications were opened
with `tools/perinkpheral run`; DOWN and UP were pressed four times each, except in donut.c,
which was left to spin. Medians and ranges are over the frames each run logged.

| Measured | All `-Os` | `gfx`, `map` at `-O2` | `gfx`, `map`, `wasm3` at `-O2` |
| --- | ---: | ---: | ---: |
| ISS, frames with the map | 724-730 ms (3) | 606-622 ms (5) | 606-614 ms (3) |
| donut.c, median of frames over 90 ms | 144 ms (31) | 143 ms (39) | 135 ms (40) |
| Earthquakes, frames over 90 ms | 104-108 ms (3) | 118-122 ms (5) | 106-111 ms (5) |
| AirTraffic, heaviest frames | 49-58 ms, one of 1,105 ms | 49-59 ms | 49-52 ms |
| Main image | 2,017,088 B | +3,104 B | +15,872 B |
| Recovery image | 870,656 B | +608 B | +608 B |

The image sizes are of these builds, which carry the log; without it the main image grows
from 2,001,568 to 2,017,440 bytes. donut.c's own summary (UP), in separate runs of 100 to
187 frames: 142 ms a frame at `-Os`, 132 ms with `wasm3` at `-O2`.

- The map frame shortens by about 110 ms with `gfx` and `map`; `wasm3` does not change it.
- donut.c, whose time is the interpreter's, shortens by about 6-7 % with `wasm3` only.
- Earthquakes and AirTraffic do not separate from the run-to-run spread: their heaviest
  frames move both ways between configurations. AirTraffic's single frame of 1,105 ms,
  in the first run only, was not repeated in any run and is not attributed. World Clock
  logged too few frames in the later runs to compare.

### Flash in QIO

The flash's status register read `0x0200`: its QE bit is set from the factory. A build
with `CONFIG_ESPTOOLPY_FLASHMODE_QIO` booted with "Enabling default flash chip QIO",
"SPI Mode : QIO" and "flash io: qio". donut.c: 142 ms a frame in DIO, 142 ms in QIO
(maxima 165 and 161 ms, frame intervals 558 and 555 ms). The interpreter's instruction
fetch is therefore served by the cache; placing it in IRAM is not expected to help and
was not measured.

### The whole firmware for speed

With `CONFIG_COMPILER_OPTIMIZATION_PERF` the main image is 0x213590 bytes and overflows
`ota_0` by 0x13590 bytes (79,248 B). That build also carried temporary measuring code, a
few hundred bytes, which does not change the conclusion. GCC also reports `-Wformat-truncation` in
`components/ui/kit.c` at that level, an error under `-Werror`. A release image was not
built at that level.

### Applications for speed

Built with `-O2` instead of `-Oz`, donut.c drew a frame in 112 ms instead of 142 ms on
the device (108 ms with `wasm3` at `-O2` as well). Across the 24 catalog applications the
modules grow from 280,793 to 464,738 bytes (+66 %, from +36 % to +170 % each), beyond the
320 KiB `appcode` partition, and the build's estimate of the application area reaches
207.4 KB for AirTraffic (125.7 KB at `-Oz`) against the 112 KiB area. Not adopted; an
application that needs the speed could choose it if the build offered such a choice.

### The interpreter's loop check

Under wasm3 on a desktop host, removing the `m3_Yield()` call from `ContinueLoop` and
`ContinueLoopIf` shortened donut.c's frame by about 3 %. The call is what stops a handler
that loops without calling; it stays.

## Consequences

- The main image grows by 15,872 bytes and recovery by 608 bytes; the development image
  leaves 79,712 bytes of `ota_0`, recovery 46,240 bytes of `factory`.
  The map's later changes in the same release ([0018](0018-drawing-and-store-costs.md))
  add 1,056 bytes: 2,018,496 in all, 78,656 bytes of `ota_0` left.
- A map frame takes about a sixth less of the processor; applications' code runs about
  6-7 % faster.
- The source is unchanged; only the optimization level differs. The simulator, whose
  reference pictures the scenarios check, already builds these components with `-O2`.

## Reopen when

- The main or the recovery image approaches its partition: `-Os` for `wasm3` returns
  12.8 KB, for `gfx` and `map` 3.1 KB.
- The build offers applications a choice of optimization level.
