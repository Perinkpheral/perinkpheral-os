<img src="assets/mark/mark-on-paper.svg" width="96" alt="The perINKpheral mark: two corners of an empty frame">

# perINKpheral

perINKpheral is a desk e-paper display with four buttons, built on an ESP32-C6.
Its firmware, **Perinkpheral OS**, is an operating system for e-paper built on
FreeRTOS and ESP-IDF. Applications are WebAssembly modules (ABI 3), installed from a
catalog without reflashing.

This repository contains the firmware, the recovery image, the SDK and the tools.

[Project](https://perinkpheral.dev) -
[Getting started](https://perinkpheral.dev/start) -
[Hardware](https://perinkpheral.dev/hardware) -
[Web flasher](https://perinkpheral.dev/flash) -
[Device setup](https://perinkpheral.dev/setup) -
[Firmware](https://perinkpheral.dev/firmware) -
[Developer documentation](https://perinkpheral.dev/sdk)

Application guide (PDF):
[English](https://github.com/Perinkpheral/perinkpheral-os/releases/latest/download/perinkpheral-app-guide.pdf),
[Russian](https://github.com/Perinkpheral/perinkpheral-os/releases/latest/download/perinkpheral-app-guide.ru.pdf).
User manual (PDF):
[English](https://github.com/Perinkpheral/perinkpheral-os/releases/latest/download/perinkpheral-manual.pdf),
[Russian](https://github.com/Perinkpheral/perinkpheral-os/releases/latest/download/perinkpheral-manual.ru.pdf).

## Installation

1. Connect the board over USB.
2. Open the [web flasher](https://perinkpheral.dev/flash) and choose a fresh install.
   A fresh install erases the board and installs the bundled applications.
3. After the restart the device shows the Wi-Fi setup screen with a QR code. Scan it
   and finish the setup in the browser.

## Updates

- Open **Firmware** on the device's web page and check for updates, or choose a
  `perinkpheral.bin` file.
- The device prepares the update and asks for OK on its own screen.
- An update over Wi-Fi replaces the main firmware only. Settings and applications
  are kept.

## Recovery

- Recovery is a separate image that installs the main firmware. A failed update
  returns the device to recovery.
- **Device > Enter recovery** on the web page opens recovery without an update.
- In recovery, BACK (**Exit recovery**) starts the installed firmware if it is valid.
- Recovery runs the `perink-recovery` access point at `http://192.168.4.1` and also
  joins the saved Wi-Fi network.
- To update recovery itself, use **Keep data** in the web flasher, or run
  `idf.py -p "$PORT" recovery-flash` from `firmware/`. The command writes recovery
  only.

## Versions

Firmware versions are MAJOR.MINOR.PATCH:

- PATCH: fixes and small changes. Updates over Wi-Fi.
- MINOR: backward-compatible changes and new features. Applications and settings
  keep working. Updates over Wi-Fi.
- MAJOR: backward compatibility is not promised. The update may need the web
  flasher or a USB flash through recovery; release notes say how.

## Build

Requirements: ESP-IDF 5.5, wasi-sdk and Java 21 or later. CI uses ESP-IDF 5.5.5 and
wasi-sdk 34. `tools/perinkpheral` builds the Kotlin tools on first use.

```sh
export WASI_SDK_PATH=/path/to/wasi-sdk
. "$IDF_PATH/export.sh"
cd firmware
idf.py build
```

The build downloads the preinstalled applications at the commit pinned in
`firmware/preinstalled.properties` and caches them in the build folder. Without
network, set `PERINKPHERAL_APPS` to a perinkpheral-apps checkout that contains the
commit.

Host tests, from the repository root (Java 21, a C compiler, Make; with
`WASI_SDK_PATH` set they include the interpreter, delivery and frozen ABI checks):

```sh
make -C firmware/test/host test
```

CI builds and tests every push. Each successful push to `main` creates a
[release](https://github.com/Perinkpheral/perinkpheral-os/releases) with release and
debug firmware, the guides and the glyph packs.

Recipes for flashing, testing and driving a device: [AGENTS.md](AGENTS.md).

## Repository

- `firmware/` - ESP-IDF project, components, system applications, tests.
- `recovery/` - recovery image, built with the main firmware.
- `sdk/` - application contract, library, CMake support, capability checks, the
  Hello sample.
- `tools/` - command line, Kotlin core, simulator, screen preview.
- [docs/](docs/README.md) - specification, application guide, user manual, web API,
  decisions.
- [hardware/](hardware/README.md) - panel notes, case model and print files.

## Related repositories

| Repository | Contents |
|---|---|
| [perinkpheral-apps](https://github.com/Perinkpheral/perinkpheral-apps) | Official applications and catalog |
| [perinkpheral-clion-plugin](https://github.com/Perinkpheral/perinkpheral-clion-plugin) | CLion plugin |
| [perinkpheral-hacs](https://github.com/Perinkpheral/perinkpheral-hacs) | Home Assistant integration for HA Companion |
| [perinkpheral-dev-portal](https://github.com/Perinkpheral/perinkpheral-dev-portal) | Site, assembly guide and web flasher |

## License

[MIT](LICENSE). Departure Mono and Jersey and their generated bitmaps:
SIL OFL 1.1 ([Departure Mono](assets/fonts/OFL-DepartureMono.txt),
[Jersey](assets/fonts/OFL-Jersey.txt)). Map land data: [Natural
Earth](https://www.naturalearthdata.com/) 1:10m, public domain.
