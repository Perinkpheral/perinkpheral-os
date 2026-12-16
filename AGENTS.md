# AGENTS.md

Recipes for coding agents: building, flashing, testing, driving a device, and the
driver constraints that the code does not show. Read [CLAUDE.md](CLAUDE.md) first: it
holds the rules, the current phase and the map of sources. Behaviour is specified in
[docs/specification.md](docs/specification.md). Where this file and CLAUDE.md
disagree, CLAUDE.md wins.

All commands run from the repository root unless a step says otherwise.

## Toolchain

- ESP-IDF v5.5 (verified on v5.5.5) with `"$IDF_PATH/export.sh"` sourced.
- wasi-sdk (verified with 34), with `WASI_SDK_PATH` pointing at it. The firmware build
  needs it: the firmware carries its system applications as wasm.
- Java 21 or later for `tools/perinkpheral`. The launcher builds the tools on first use
  and after their sources change.
- A C compiler for the host tests, `preview`, the simulator and `app-check`.
- Node.js for the device page tests; Chromium and poppler-utils for PDFs; ffmpeg for
  `video`.
- pre-commit 4 for the commit hooks: `pre-commit install` once per clone.

## Commit hooks

`.pre-commit-config.yaml` runs on every commit and in CI's Lint job on every file. A
failed hook fails the commit; formatters rewrite the files and the commit is repeated.

| Files | Hooks | Rules |
|---|---|---|
| C | clang-format, cppcheck | `.clang-format`; `tools/lint/cppcheck-suppressions.txt` names each accepted finding and why |
| Kotlin | ktlint 1.8 (`tools/lint/ktlint`) | `.editorconfig`: IntelliJ IDEA style, 120 columns |
| JavaScript | ESLint 9 | `eslint.config.cjs`: recommended plus strict rules; the page's scripts share one scope |
| Python | ruff check, ruff format | `ruff.toml` |
| Shell | shellcheck | |
| All text | whitespace, line ends, YAML/JSON/TOML syntax, large files, keys, `tools/lint/text_rules.py` | no en or em dash; no Russian in the comments of C, Kotlin, JavaScript, TypeScript and Python |

- Not formatted: the contract headers (`sdk/host_api.h`, `sdk/host/`), the specimen that
  `AppCheckTest` edits by its lines, vendor code and generated files.
- `pre-commit run --all-files` checks the whole tree.
- A finding is fixed, not silenced. An accepted false finding gets an inline
  suppression with its reason (`cppcheck-suppress`, `eslint-disable-next-line ... --`,
  `noqa: ... -`).

The board enumerates as USB-Serial/JTAG (VID 0x303A, PID 0x1001): `/dev/ttyACM*` on
Linux, `/dev/cu.usbmodem*` on macOS. The name changes with the socket; the recipes
call it `$PORT`. The port disappears during reset and light sleep; look it up again
after the board enumerates.

## Checks by change

Run every row that matches the change. Report the real output.

| Changed | Run |
|---|---|
| Any firmware C | `cd firmware && idf.py build` |
| A pure module, `appsys`, `appstore`, the contract headers | `make -C firmware/test/host test` (with `WASI_SDK_PATH`) |
| Scenes, views, the kit, words, icons | `make -C firmware/test/host test`; `tools/perinkpheral preview` and look at the PNGs; `tools/perinkpheral sim-test firmware/test/sim` |
| The device page (`firmware/main/web/`) | `for test in firmware/test/web/test_*.js; do node "$test"; done` (CI runs all of them); `tools/cli/gradlew -p tools/cli check` |
| Web routes or their parameters | `tools/perinkpheral check-api`; update `docs/api/openapi.yaml` |
| Kotlin tools (`tools/core`, `tools/cli`) | `tools/cli/gradlew -p tools/core check`; `tools/cli/gradlew -p tools/cli check` |
| `sdk/lib`, `sdk/check`, the builder | the host tests; `tools/perinkpheral app-check` on a clean clone of perinkpheral-apps |
| A generator or its inputs | `tools/perinkpheral check-generated` |
| The guide | `tools/perinkpheral guide-units missing ru` (must print nothing); `tools/perinkpheral check-limits docs/guide/source/guide.html`; `tools/cli/gradlew -p tools/core documentationTest`; build both PDFs and look at the changed pages |
| The manual | `tools/perinkpheral manual-units missing ru`; build both PDFs |
| `docs/specification.md`, `AGENTS.md`, `SECURITY.md` | `tools/cli/gradlew -p tools/core documentationTest` |
| The enclosure exporter | `python -m unittest discover -s tools/case -p 'test_*.py'` (Python 3.12, `tools/case/requirements.txt`) |

Gradle caches test results and does not see changes outside its own sources. After a
change to the firmware or the SDK, add `--rerun-tasks` to every `gradlew` command
above.

## Firmware

Build (the ESP-IDF project is `firmware/`):

```bash
. "$IDF_PATH/export.sh"
cd firmware
idf.py build
```

- This also builds the recovery project into `build/recovery/` and checks main and
  recovery against their partitions.
- `IDF_SKIP_CHECK_SUBMODULES=1` before `idf.py` skips a git check that needs the
  network.
- After editing `main/Kconfig.projbuild` or adding a component: `idf.py reconfigure`.
- `firmware/CMakeLists.txt` takes the version from `APP_VERSION` when it is set.

The `apps` partition image holds the applications listed in
`firmware/preinstalled.properties`, taken from the catalog repository at the pinned
commit:

- The build downloads them from raw.githubusercontent.com once and keeps them in the
  build folder.
- Without network, set `PERINKPHERAL_APPS` to a perinkpheral-apps checkout that has the
  commit (any branch; files are read from the commit).
- With neither, the build stops and says so.
- `CONFIG_APP_BUNDLE_APPS=n` generates an empty `apps` image.
- Move the pin to the catalog's main with
  `tools/perinkpheral preinstalled bump firmware/preinstalled.properties`; it prints
  each application's version change. Commit the file it changed.

Release build, without development tools, from `firmware/`:

```bash
APP_VERSION=$(cat ../VERSION) idf.py -B build-release \
    -D SDKCONFIG=build-release/sdkconfig \
    -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.release" build
```

`build-release/perinkpheral.bin` is the release asset. CI computes the released
version itself: the greater of `VERSION` and the latest version tag with its patch
incremented. Every push to `main` publishes a release after the checks pass; other
branches build without publishing (`.github/workflows/ci.yml`).

## Releases

- Every push to `main` releases the greater of `VERSION` and the latest `v*` tag
  with PATCH raised.
- For a MINOR or MAJOR release, set `VERSION` to the new `X.Y.0` in the change that
  needs it (CLAUDE.md, "Versions").
- A MAJOR release states in `CHANGES.md` how to install it: over Wi-Fi, through
  recovery or with the web flasher.

## Flashing over USB

| Command (from `firmware/`) | Writes | Keeps |
|---|---|---|
| `idf.py -p $PORT flash` | bootloader, partition table, OTA metadata, recovery, main, `apps` with the preinstalled applications | `nvs` |
| `idf.py -p $PORT app-flash` | main; clears OTA metadata, so recovery starts (press BACK there to try main) | `nvs`, recovery, `apps` |
| `idf.py -p $PORT recovery-flash` | recovery only | main, OTA metadata, all data |
| `ESPPORT="$PORT" idf.py -B <build> migration-flash` | bootloader, partition table, OTA metadata, recovery, main; for moving a pre-recovery device to the recovery layout | all data partitions |
| `idf.py -p $PORT erase-flash` | erases everything | nothing |

The layout is `firmware/partitions.csv`, shared by main and recovery. A change to it
reaches a device only over USB.

- `flash` replaces the installed applications.
- Never erase the whole flash or write `apps.bin` during a migration.
- `esptool` v5 spells commands with dashes (`write-flash`, `read-flash`); v4 uses
  underscores.
- Entering the ROM bootloader by hand: hold BOOT while powering up or resetting.

## Firmware over the network

1. `curl -X POST http://<address>/api/ota/recovery` and wait for recovery.
2. `curl --data-binary @firmware/build/perinkpheral.bin http://<address>/api/ota`.
3. Press OK on the device within a minute; an unanswered upload is refused.

- The device restarts into the new image on probation and keeps it once the web server
  is up and the device is on its network. With no saved network and Wi-Fi enabled, the
  setup access point and 20 seconds of uptime suffice. With Wi-Fi deliberately off, the
  web server and 20 seconds suffice; the next update then needs recovery entered with
  BACK at reset.
- `GET /api/status` reports `mode` (`application` or `recovery`) and `on_probation`.
- Manual recovery: Device > Enter recovery on the page, or
  `POST /api/ota/recovery?manual=true`.
- In recovery, BACK ("Exit recovery") validates and tries the installed main. A
  damaged image must be replaced by an upload.
- Recovery always runs the open `perink-recovery` access point at `192.168.4.1`, beside
  the saved Wi-Fi. It serves only `/`, `GET /api/status` and `POST /api/ota`.
- `tools/perinkpheral flash` does steps 1-3 for `firmware/build/perinkpheral.bin`.

## Console and log

- `tools/perinkpheral console "$PORT" --seconds 30` captures the USB console. Opening
  the port does not reset the board.
- `curl http://<address>/api/log` returns the last 4 KB of the log; `l` in the
  development console prints the same.
- After a fault, `GET /api/status` has `last_panic`. Resolve its addresses with
  `riscv32-esp-elf-addr2line -pfiaC -e firmware/build/perinkpheral.elf <addresses>`.

## Tests

Host tests: `make -C firmware/test/host test`.

- With `WASI_SDK_PATH` set they include the ABI 3 snapshot and frozen package checks,
  `test_app` (builds `firmware/test/host/apps/probe` and runs it in the real
  interpreter) and `test_delivery`.
- ESP-IDF is not needed. Java 21 is, for the language, layer and city-table checks.

Tools and device page:

```bash
tools/cli/gradlew -p tools/core check     # builder safety, endurance observer, publishing, update client, documentation
tools/cli/gradlew -p tools/cli check      # includes pageTest, the development page
for test in firmware/test/web/test_*.js; do node "$test"; done
```

These use temporary files and simulated endpoints, never a device or live GitHub.

Simulator scenarios: `tools/perinkpheral sim-test firmware/test/sim` and
`tools/perinkpheral sim-test docs/examples/poll-formats/tests`.

- Scenarios run in parallel, one per processor; `--jobs N` limits them, `--jobs 1` runs
  them one by one.
- `wait` is real time; `forward` advances the simulated clock deterministically.
  `"serial": true` prevents overlap but not the timing dependence of `wait`.
- A missing expected PNG is written and the test fails. A mismatch writes
  `<name>.actual.png`. Look at every new or changed picture before committing it;
  `--update` rewrites expected pictures.

Capability checks of applications: `tools/perinkpheral app-check <folder>`.

- Builds every application of the folder, then compiles each non-system application
  natively with sanitizers against the stand-in host and runs the capability checks
  and its own `test/*.c`. Applications with `"system": true` skip both.
- `--only <capability>` and `--app <name>` narrow the run.
- An application's inputs (time, store, mocked answers) are its `test/check.json`;
  the schema is `sdk/check/README.md`.

Host tests and the simulator run on Linux in CI. Compile new C with gcc on Linux
before pushing: glibc's FORTIFY and LeakSanitizer find what macOS does not.

## Adding a call

ABI 3 is frozen: only additions are allowed (CLAUDE.md, "Contract"). An import touches
six places; steps 1-3 are its three firmware integration points:

1. Its declaration in the subject header under `sdk/host/`, with its
   `HOST_SINCE_<name>` stamp.
2. Its `HOST_FUNCTION` in `firmware/components/appsys/app_api_<area>.c`. The import
   table is generated from the header.
3. A case in `firmware/test/host/apps/probe` with its check in
   `firmware/test/host/test_app.c`.
4. Its native stand-in in `sdk/check/standin.c`; without it, an application that
   imports the call does not link for `app-check`.
5. The record: `tools/perinkpheral contract snapshot`. The check refuses an
   unrecorded call.
6. Its description in the guide (`docs/guide/source/guide.html` and the Russian pair).

An export that Perinkpheral OS calls goes into the header and is called in
`firmware/components/appsys/app.c`; the build counts the exports and stops until it
is called. An application relying on an increased limit declares an explicit firmware
minimum in its manifest.

## Generated files and documents

```bash
tools/perinkpheral check-generated
tools/perinkpheral check-api
tools/perinkpheral guide-units missing ru
tools/perinkpheral check-limits docs/guide/source/guide.html
tools/perinkpheral guide
tools/perinkpheral guide --language ru
tools/perinkpheral manual
tools/perinkpheral manual --language ru
```

- `check-generated` regenerates fonts, the icon table, marks, the spelling table, the
  city table, map land data and guide screens and compares them with the committed
  files: text by bytes, PNG by pixels. The map check needs the cached source, network
  access, or `--source <geojson>`.
- The guide's sources are `docs/guide/source/guide.html` and `guide.ru.txt` (an
  English line, then its Russian line). The manual's are
  `docs/manual/source/manual.html` and `manual.ru.txt`; its pictures are rebuilt with
  the scripts in `docs/manual/README.md`.
- `guide-units missing ru` exits successfully even when it prints missing units; CI
  requires empty output.
- PDFs and translated HTML are local outputs, never committed.
- CI's "Generated files and guides" job builds all four PDFs from the checked sources
  and attaches all four PDFs and the glyph packs to each release.
- The device page is assembled in CI and in each firmware build; there is no committed
  copy.
- Frozen ABI packages are inputs; never regenerate them to make a check pass.
- For glyph sheets without a graphics session, set
  `JAVA_TOOL_OPTIONS=-Djava.awt.headless=true`.

Fonts:

- `tools/perinkpheral font <ttf or otf> --px N --name <id> --out
  firmware/components/gfx/fonts/<id>.h` rasterizes printable ASCII at one bit a pixel.
- Departure Mono (`assets/fonts/DepartureMono-Regular.otf`) is rasterized once at
  11 px (`--px 11 --name departure_11`); its sizes are whole multiples.
- Jersey uses four separately rasterized faces. Sizes and family mappings are in
  `firmware/components/gfx/gfx.c`.
- Glyph packs: `tools/perinkpheral glyph-packs --out <dir>`. Spelling tables:
  `tools/perinkpheral spelling --out firmware/components/gfx/spelling.h`.

## Driving a device

Set `PERINKPHERAL_HOST` to the device's address (second page of About). Injected
presses, opening and running applications and the USB console (`usb`) need a
development build; screen capture, status, log and OTA also work on release builds.

| Command | Does |
|---|---|
| `tools/perinkpheral shot out.png` | saves the frame the panel shows |
| `tools/perinkpheral press 3 3 2 --shot out.png` | presses buttons (`1`-`4` short, `1L`-`4L` long), waits for the panel |
| `tools/perinkpheral open clock` | puts an installed application on the screen |
| `tools/perinkpheral run <app dir> --shot out.png` | builds, uploads, restarts and opens the application, without reflashing |
| `tools/perinkpheral flash` | uploads `firmware/build/perinkpheral.bin` through recovery; asks for OK on the device |
| `tools/perinkpheral flash --apps` | also rebuilds and uploads `sdk/apps` (development builds only) |
| `tools/perinkpheral status`, `log [--follow]` | status and log |
| `tools/perinkpheral usb $PORT --keys 3,2 --out shot.png` | presses and a frame over the USB console, without network (`q` `w` `e` `r`: long press of 1-4) |
| `tools/perinkpheral preview [dir]` | renders Perinkpheral OS's screens natively to PNG, before flashing |

- Verify a UI change on the device's panel, not only in `preview`.
- `preview` compiles `gfx`, the window manager, `firmware/main/screens.c` and
  `recovery/main/screen.c` natively (`tools/preview/Makefile`).
- Publishing applications to a GitHub repository:
  `tools/perinkpheral publish <folder> --repo owner/repository`. It replaces only
  `catalog/` on the default branch; include every application to keep.

Stress ramps on a bench device (manual, not CI):

```bash
tools/perinkpheral stress-run --out <empty-directory> --host <device> \
    --bench <computer-LAN-address> --axes a,b,c,d,e,f,g --serial <port> --quick
```

- Axes A, B and G work on release builds; C-F need development tools and wasi-sdk.
- C-F and B's install part need a restorable remembered application or
  `--allow-remembered-change`.
- The runner never resets to defaults, changes Wi-Fi or injects OK. It writes
  `steps.jsonl`, `serial.log`, a cleanup inventory and `report.md`; any failure exits 1.
- Ramps and limits: `docs/testing/load.md`. Run directories hold device settings; keep
  them private.

## IDE

Three CMake projects, each opened as a folder. Application projects and the root
project need `WASI_SDK_PATH` in the CMake environment.

- **An application or a folder of them.** `tools/perinkpheral new <directory> --author
  "Your name"` creates one with a `CMakeLists.txt`. Targets: `<name>`,
  `<name>-package`, `<name>-run`, `<name>-serve`. `PERINKPHERAL_HOST` comes from the
  environment or a CMake variable. The module is `sdk/cmake/perinkpheral.cmake`.
- **The repository root.** The sample and system applications, plus targets
  `host-tests`, `guide`, and with `IDF_PATH` set `firmware` and `firmware-send`.
- **`firmware/`**, for the firmware's code. `firmware/cmake/environment.cmake` finds
  ESP-IDF and wasi-sdk; or pass `-DIDF_PATH=` and `-DWASI_SDK_PATH=`. The IDE builds
  into its own directory; what is flashed is `idf.py`'s `firmware/build`.

## Panel driver

`firmware/components/epd/epd.c` follows Waveshare's `epd4in2_V2` command sequence with
the adaptations in `hardware/README.md`. Measured constraints:

- **Two transports.** Main (`CONFIG_EPD_SPI_DMA=y` in `sdkconfig.defaults`): SPI2 through
  the GPIO matrix at 10 MHz with DMA, CS low over each transfer, one clock of CS setup
  and hold. Recovery and the fallback: bytes clocked by hand (`tx_registers()`), mode 0,
  at least 75 ns per clock half, CS toggled per byte; keep the twelve-NOP delays.
- **The lines are on SPI2 only during a show** (`stay_up()` to `deep_sleep()`, light
  sleep held off), on the GPIO registers at CS high and SCLK low otherwise.
- **A failed SPI2 transfer fails the show**: the controller is reset and sent to sleep,
  and the display service sends the next frame whole.
- **Every BUSY wait is bounded**: init 1 s, full 4 s, partial 3 s. A timed-out refresh
  resets and sleeps the controller. After deep sleep (`0x10`) BUSY stays high; the next
  show starts with a hardware reset.
- **Reset and sleep waits** (`CONFIG_EPD_QUIET_GAP=y` in main): the reset pulse comes
  at least 200 ms after the controller last worked and 10 ms after RST went high, BUSY
  is read 10 ms after it, nothing is waited after the sleep command. Recovery keeps
  Waveshare's 100 ms waits. If BUSY timeouts or a grey image appear, build with
  `CONFIG_EPD_QUIET_GAP=n` (`docs/decisions/0019-panel-waits.md`).
- Block CS hung BUSY on the bench in 2026-11 and works since 2026-12-15
  (`docs/decisions/0016-panel-spi-dma.md`). If the grey image or BUSY timeouts return,
  build with `CONFIG_EPD_SPI_DMA=n`.

Further facts:

- Over SPI2 a frame takes 12 ms and the CPU is free; by hand a byte takes about
  8 microseconds, a frame 0.12 s, all of it on the CPU.
- Over SPI2 a partial window is widened to whole rows, which go in one transfer.
- Only `display.c` touches the panel. The main event loop submits completed frames to
  `display_show(frame, reason)`; the service keeps a copy of the panel, skips an
  unchanged frame and may answer "deferred".
- The first image after boot is full: it fills RAM 0x26 that partial updates compare
  against. The panel sleeps (mode 1, RAM kept) after a full show and after a
  partial one for data; 1.5 s after a partial one for a press, a request or a row of
  pictures (`refresh_policy_expects_more()`, `display_rest()`).
- No waveforms of our own (`0x32`).

## Board and system

- GPIO16/17 are UART0 TX/RX and here BUSY and CS: the console is on USB-JTAG
  (`sdkconfig.defaults`). The efuse that silences the ROM boot log is irreversible: do
  not touch it.
- IOMUX SPI2 on the C6 is CS0 = GPIO16, MISO = GPIO2 (BUSY and button 3). The panel
  takes SPI2 through the GPIO matrix, without MISO.
- `CONFIG_FREERTOS_HZ=1000`. At 100 Hz `pdMS_TO_TICKS(5)` is zero and the button task
  starves the rest; the boot log then stops after the button pins are reported.
- `board_init()` drives the antenna switch before the radio starts.
- The partition table and the bootloader cannot change over the air. Only
  `recovery/main/ota.c` writes the main slot. A new image is confirmed by the
  probation task, never at boot.
- `settings_start()` falls back to defaults for invalid stored values;
  `reset_early_init()` runs before anything opens NVS. Main's `settings.c` owns the
  settings; recovery's reads them through a read-only partition descriptor.

## A device that does not answer

- Main firmware: hold buttons 1 and 4 (UP and BACK) together for ten seconds. The
  device restarts whatever its tasks are doing; the count runs in interrupts
  (`firmware/components/input/buttons.c`).
- When the screen still answers: Settings > Restart.
- To enter recovery at the next reset, hold BACK through the bootloader's three-second
  window. Recovery reads only OK and BACK and does not run the ten-second combination.
