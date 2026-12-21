# perINKpheral

perINKpheral is a desk e-paper display: a 4.2" 400x300 black-and-white panel, four
buttons and an ESP32-C6. Its firmware is Perinkpheral OS, an operating system for
e-paper built on FreeRTOS and ESP-IDF. Perinkpheral OS runs WebAssembly applications
installed from a catalog without reflashing.

This repository is `Perinkpheral/perinkpheral-os`: the firmware, the recovery image,
the SDK, the tools and the documentation. This file is the entry point for coding
agents. Read it whole before any change; it says where each answer is kept.

## Names

- `perinkpheral` in code, file names and domain names; `perINKpheral` in prose
  headings; `perINKpheraL` only as the wordmark.
- **Perinkpheral OS** is the operating system, in English and Russian. Use it in prose
  instead of "host". Existing identifiers (`host_api.h`, `HOST_*`, `host.c`) keep
  their names.

## Sources of truth

Each topic has one maintained source. Look there before answering or changing
anything; do not rely on memory or on this summary for numbers.

| Topic | Source |
|---|---|
| Application contract (ABI 3): calls, constants, limits, struct layouts | `sdk/host_api.h`, `sdk/host/*.h` |
| Recorded contract snapshot and frozen packages | `sdk/abi/3.txt`, `sdk/abi/3/`, `sdk/abi/README.md` |
| Firmware behaviour: memory, execution, navigation, network, web UI, catalogs, power, CI | `docs/specification.md` |
| Build, flash, test and device recipes | `AGENTS.md` |
| Panel and board findings | `hardware/README.md` |
| Device HTTP API, including recovery | `docs/api/openapi.yaml` |
| Capability checks and the stand-in host | `sdk/check/README.md` |
| Simulator | `tools/simulator/README.md` |
| Application developer guide | `docs/guide/source/guide.html` (English), `guide.ru.txt` (Russian pairs) |
| User manual | `docs/manual/source/manual.html`, `manual.ru.txt` |
| Security scope and accepted limitations | `SECURITY.md` |
| Decisions and studies | `docs/decisions/` |
| Release notes | `CHANGES.md` |

Order of authority: the headers, then `docs/specification.md`, then the guide. A
disagreement between them is a defect: report it, do not pick one silently.

## Current phase

- Firmware 0.2.2 is released. ABI 3 is frozen.
- Release qualification is complete: acceptance and the endurance run completed
  successfully.
- Accepted changes: bug fixes, UI and UX fixes, application polish.
- Not accepted: new features, new calls, redesigns. Polish keeps the approved design
  and changes the fewest pixels.
- A finding that breaks normal use, loses data or crashes is fixed now.

## Principles

In priority order. A proposal that conflicts with a higher one is rejected.

1. **Peripheral, not a monitor.** No backlight, no motion, no demands for attention.
   The refresh policy is conservative.
2. **Not a thin client.** The device fetches its data, runs the application and draws
   the frame. No server renders for it.
3. **The user's data stays the user's.** Requests go from the device to the source.
   No project backend, no accounts, no telemetry.
4. **It has buttons.** Applications react to presses. A long press of BACK always
   returns the screen to the user.
5. **Battery operation.** The device can run from its battery. Battery life is not
   specified in version 1.
6. **Cheap to repeat.** Common DIY parts, no custom PCB, an FDM-printed case.
7. **The user decides what is on the screen.** Applications are installed from
   catalogs; anyone can write and publish one.

## Hardware

The hardware is assembled and verified. The wiring is fixed. Full BOM, pins and
board notes: `docs/specification.md`, "Hardware".

- Seeed XIAO ESP32-C6: RISC-V 160 MHz, 512 KB SRAM, 4 MB flash, **no PSRAM**.
- Waveshare 4.2" e-Paper Module, V2 panel, controller SSD1683.
- A module of four buttons, active low: 1 UP, 2 OK, 3 DOWN, 4 BACK.
- A 1S Li-Ion battery with a protection board, charged over USB-C.
- Battery voltage and the power source are not measured, by decision. Do not propose
  dividers or an ADC.
- Flash layout: `firmware/partitions.csv`. The partition table and the bootloader
  change only over USB, never over the air.
- Do not touch GPIO9, GPIO12/13, GPIO15, GPIO3/14 (antenna switch, owned by
  `firmware/components/board`). GPIO16/17 are UART0 and carry the panel's BUSY and
  CS: the console is on USB-JTAG only.

## Architecture in brief

- **One application at a time.** One wasm3 instance (interpreter v0.9.0) in a 112 KB
  application area. An application is unloaded whenever it leaves the screen and is
  loaded again for background delivery; it restores itself from its store and its
  session.
- **One event loop owns the state.** The main event loop (`host_run`) owns settings,
  the application list, scenes and navigation. Other tasks read published snapshots
  and change state only by posting a command through the event queue.
- **Layers.** Drivers, display service, graphics, window manager, scenes, views,
  services. Each layer knows only the layers below it. `tools/perinkpheral
  check-layers` enforces this; the table is in `docs/specification.md`.
- **Pure modules.** Logic that does not need hardware is pure C, free of ESP-IDF and
  host-tested, for example `gfx`, `firmware/components/epd/refresh_policy.c`,
  `wifi_plan`, `wm`, `deadline_table`. The complete list is the pure table in
  `tools/cli/src/main/kotlin/dev/perinkpheral/cli/Layers.kt`. Drivers only move the
  logic onto GPIO and tasks.
- **Display.** Applications draw only in `app_on_draw()`. The display service compares
  frames and decides between partial refresh, full refresh and waiting.
- **Network.** Applications have no sockets. Manifest polls, `http_send()` and
  `raw_tcp_send()` go through one queue in `firmware/main/poller.c`, one request at a
  time per device.
- **Untrusted modules.** `app.c` and `app_api_*.c` check every pointer and length
  against module memory. Those files stay free of ESP-IDF.
- **Recovery.** A separate ESP-IDF project in `recovery/` alone writes the main slot.
  A new image runs on probation until the way to the next update is open again.

## Rules

### Contract (ABI 3, frozen)

- Do not change an existing name, signature, meaning, privilege, constant, accepted
  input or struct layout. That requires a new ABI.
- Allowed growth, recorded with `tools/perinkpheral contract snapshot`: increases of
  the limits listed in `ContractSnapshot.growableLimits`, icon IDs appended
  contiguously, fields appended to `host_answer_info_t`.
- An addition carries a `HOST_SINCE_<name>` stamp. `contract snapshot --unfrozen`
  must not be used.
- Frozen packages in `sdk/abi/3/` and their hashes are test inputs. Never rebuild
  them to make a check pass.
- Adding a call touches several files; follow "Adding a call" in `AGENTS.md`.
- No pointer callbacks in the ABI: exports with fixed names only.

### Versions

Firmware versions are MAJOR.MINOR.PATCH:

| Part | Raised for | Update path |
|---|---|---|
| PATCH | fixes, refactoring, small changes; no change of the contract or of stored data | over Wi-Fi |
| MINOR | backward-compatible changes: stamped ABI additions, new features; installed applications and stored data keep working | over Wi-Fi |
| MAJOR | changes without backward compatibility: a new ABI generation, a new partition table or data layout | may need the web flasher or a USB flash through recovery |

- CI raises PATCH by itself on every release. MINOR and MAJOR are raised by hand in
  `VERSION` (AGENTS.md, "Releases").
- The ABI generation is independent of the version: a MINOR release may add stamped
  calls to ABI 3; only a MAJOR release may bring ABI 4.
- Catalog applications are `X.Y.Z`: `X.Y` is the Perinkpheral OS version they are
  compatible with, `Z` the application's own version (perinkpheral-apps,
  CONTRIBUTING.md).

### Firmware

- Do not edit `firmware/components/wasm3/wasm3` beyond its two documented local
  changes, or any `managed_components/` directory.
- Do not change the panel driver's command sequence, waveforms or waits; the reset and
  sleep waits are as `docs/decisions/0019-panel-waits.md` records. Keep the
  bounded BUSY waits; the main firmware's SPI2 transfers as `AGENTS.md`, "Panel
  driver", describes them; and per-byte CS with hand-clocked bytes in recovery and the
  fallback (`docs/decisions/0016-panel-spi-dma.md`).
- Do not keep more than one wasm instance or more than one TLS connection.
- Do not design for PSRAM.
- Do not add Arduino, ESPHome, LVGL, GxEPD2 or Home Assistant code.
- Do not build a declarative JSON layout into Perinkpheral OS.
- A new task gets its priority in `firmware/components/board/include/priorities.h`
  before it is written. Tiers: input 10, the main event loop 6, servers 5,
  background work 4, the rest 0-2. A task that only computes goes below the main
  event loop. Nothing of ours runs above 10; ESP-IDF's radio tasks (18-23) are not
  ours to move.
- A new component, pure module or service gets its place in the layer tables of
  `tools/cli/src/main/kotlin/dev/perinkpheral/cli/Layers.kt`.
- Single-source definitions are checked by the build: call signatures
  (`sdk/host_api.h`), task priorities (`priorities.h`), web route admission
  (`web_route_t`), flash promises (`firmware/main/flash_budget.c`), the guide's
  limits table (`check-limits`). Change the source, not a copy.

### Hardware debugging

- Read the vendor's reference code and the datasheet first, then form hypotheses.
- Do not suggest "check the wires".
- Do not erase the whole flash or factory-reset a device without the owner's
  instruction: it holds settings, credentials and applications.

### Verification

- Run the checks that cover the change (`AGENTS.md`, "Checks by change") and report
  their real output. A failed or skipped check is reported as such.
- UI changes are verified by looking at rendered frames (`preview`, simulator
  `shot`) and on the device's panel.
- Simulator expected pictures are accepted only after they have been looked at. CI
  never accepts a changed picture.

## Conventions

- All repository text is English: code, comments, commits, documentation, the device
  page. Use a plain hyphen `-`, never an en or em dash.
- Russian exists only beside an English original, which governs:
  `docs/guide/source/guide.ru.txt`, `docs/manual/source/manual.ru.txt`,
  `firmware/components/words/words.c`, application `strings/ru.json`. Names are never
  translated (E-Ink, SDK, calls, constants).
- Nothing depends on one machine: no home-directory paths, no fixed serial port
  names, no OS-specific steps. Use `$PORT`, `$IDF_PATH`, `WASI_SDK_PATH`.
- Formatting and lint rules are the commit hooks' (AGENTS.md, "Commit hooks").
- C: SPDX header in every source file, C11, 4 spaces, `snake_case`. Names carry
  meaning (`row_height`, not `h`). Meaningful numbers are named constants. Comments
  say why, not what.
- One vocabulary in identifiers and comments; plain technical verbs, no figures of
  speech:

  | Term | Meaning | Not |
  |---|---|---|
  | answer | what an application receives for a poll or `http_send()` | reply |
  | response | the HTTP response on the wire and the device's own HTTP replies | |
  | piece | one `app_on_data()` part of an answer | chunk |
  | intent | a system event delivered to subscribed applications; `notify` sends it | news, tell |
  | check | a periodic re-check run from a deadline (`power_check`) | look |
  | record | note an occurrence for a later decision (`power_record_press`) | note |
  | take | read and clear in one step (`deadlines_take_due`) | |
  | remove, erase | delete stored data or a record | forget |
  | drop | release an in-memory reference | forget |
  | space | free bytes or sectors (`HOST_ERR_NO_SPACE`) | room |
  | valid | passes the checks | sound |
  | reload | read a list or a file again | read anew |
  | alloc, free | allocate and release memory | take, give |
  | deliver | hand an answer, an alarm or an intent to an application | hand over, give |

  Public names keep their spelling: the contract, the `sdk/lib` headers and
  `sdk/check/standin.h`, which applications and their tests call.

- Commit bodies say why.
- Documentation is dry specification: the subject leads the sentence, one fact per
  sentence, lists and tables for enumerations, no narrative.
- Interface text is short and standard: Save, Update, Remove, Install,
  "Invalid value.", "Storage error.". No help paragraphs under a field.
- Every decision and study gets a record in `docs/decisions/`.

## Branding

- Wordmark: `perINKpheraL` in the square font (`font_square.c`), with no plate, frame
  or dots. The square font is used for the wordmark only.
- Mark: two corners framing an empty square, the 11-cell UPDATE icon; generated into
  `assets/mark` by `tools/perinkpheral mark`.
- Device fonts: Departure Mono (default) and Jersey, both SIL OFL. No other typefaces.
- Palette: black `#141413`, paper `#E9E7E1`. Perinkpheral OS screens are black on
  white, without halftones.
- Details: `docs/specification.md`, "Branding".

## Repository layout

```
firmware/              ESP-IDF project of the main firmware (build from this folder)
  main/                event loop, scenes, views, services, settings store, poller,
                       web server and page (web/), OTA
  system/              system applications: settings, about, setup
  components/          appconf, board, deadlines, epd, gfx, map, words, input, ui,
                       net, appstore, appsys, qr, wasm3
  preinstalled.properties
                       catalog applications of a first flash and their catalog commit
  test/host/           host tests of pure modules; layer and language checks
  test/sim/            simulator scenarios and their expected pictures
  test/web/            browser tests of the device page
recovery/              separate ESP-IDF recovery project
sdk/
  host_api.h, host/    the application contract
  abi/                 ABI 3 snapshot and frozen packages
  lib/                 what applications link instead of a C library
  check/               stand-in host and capability checks
  cmake/               CMake module for application projects
  companion/           sample companion page
  apps/hello/          the SDK sample
tools/
  perinkpheral         command line launcher (Kotlin, Java 21, built on first use)
  core/, cli/          tools library and command line
  simulator/, preview/ Perinkpheral OS compiled for the computer
  stress/              stress-run applications
  case/                enclosure exporter (Python)
docs/                  specification, guide, manual, API, decisions, testing
hardware/              bench notes, case STEP and 3MF files
assets/                fonts, mark
```

## Open items

- Raw button down/up events need physical tests; preview and injected presses do not
  test the pins.
- Current consumption and battery life are unmeasured.
- Controlled power-loss tests are pending a switchable-power fixture.
- A setting for a user's self-signed server certificate is not implemented; packaged
  authority roots are.
- A server that sends its TLS handshake a byte at a time can hold the poller until the
  handshake ends (`poller_session.c`).
- Deep sleep, BLE and a TRMNL application are deferred.

## Related repositories

Siblings in the `Perinkpheral` organization: `perinkpheral-apps` (official catalog),
`perinkpheral-clion-plugin`, `perinkpheral-hacs` (Home Assistant integration),
`perinkpheral-dev-portal` (perinkpheral.dev).

## GitHub access

- GitHub API operations (PRs, issues, releases, checks) go through the `gh` CLI, authenticated once with `gh auth login --web --git-protocol ssh`; push/pull stays on SSH.
- Do not use ad-hoc PATs, `GH_TOKEN` files, or `curl` against `api.github.com` with embedded tokens. If `gh auth status` fails, run the login above and stop — do not look for a token file.
