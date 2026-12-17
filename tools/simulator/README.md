# Simulator

The simulator runs one application on a computer with the firmware's interpreter,
Perinkpheral OS API, UI kit and window manager. It exposes the rendered frame and
accepts simulated input.

## Requirements

Java 21 or later, wasi-sdk (`WASI_SDK_PATH`), a C compiler and Make.

## Running

```sh
tools/perinkpheral sim <application folder> [--language ru] [--mocks mocks.json] [--glyphs <directory>]
```

- The simulator listens at `http://127.0.0.1:8401`. Its address in a browser shows the
  page of `perinkpheral serve`: the screen, the buttons, the log and the requests below
  as buttons.
- `--glyphs <directory>` loads glyph packs for text beyond ASCII.
- `--port 0` takes a port chosen by the system; `--port-file <file>` writes its number
  once the simulator listens. `sim-test` starts every simulator this way.
- The CLion plugin uses the same address.

Other commands work against it:

```sh
tools/perinkpheral --host 127.0.0.1:8401 shot screen.png
tools/perinkpheral --host 127.0.0.1:8401 press 2
tools/perinkpheral --host 127.0.0.1:8401 log
tools/perinkpheral --host 127.0.0.1:8401 serve
```

## Device and simulator

| Device | Simulator |
|---|---|
| Panel | a frame in memory, served at `/api/screen` |
| Buttons | `/api/dev/button` |
| Store (NVS) | a folder with a file per key; the device's limits apply |
| Files (LittleFS) | the built package copied to `<state>/apps/<name>`; files the application writes stay between runs unless the package replaces them; `--state <directory>` selects the folder |
| Network | the network of the program that started the simulator (`tools/perinkpheral` or the CLion plugin), reached through `--fetcher-port` |
| Clock | the computer's clock in real time; moved by `/api/sim/forward` |

Network rules follow the firmware (`app_manifest_is_same_host`,
`app_manifest_allows_url`, `app_manifest_redirect_keeps_headers`):

- A GET follows at most three redirects. An application's own request stays inside
  its `hosts`.
- Application headers are dropped on a change of host or a downgrade from HTTPS to
  HTTP.
- An application's `certificates` are trusted for its requests beside the computer's
  roots.

## Requests beyond the device API

| Request | Effect |
|---|---|
| `POST /api/sim/background` | the application leaves the screen; it is then loaded only for deliveries, as on the device |
| `POST /api/sim/foreground` | the application takes the screen again |
| `POST /api/sim/intent?kind=started\|time_changed\|network_up\|installed\|updated` | `started`, `time_changed` and `network_up` need the manifest subscription; `installed` and `updated` call the lifecycle handlers without one |
| `POST /api/sim/alarm?id=N` | alarm N fires now |
| `POST /api/sim/forward?seconds=N` | the clock and every deadline move forward |
| `POST /api/sim/signal?rssi=N` | the access point's signal in dBm (-127 to 0); the header's bars follow it as on the device; answers `changed` or `kept` |

## Mocks

A mocks file is a JSON object of addresses and answers:

```json
{
  "https://api.open-meteo.com/*": { "status": 200, "file": "forecast.json" },
  "https://example.com/api/state": { "status": 401, "body": "{}" }
}
```

- An address ending in `*` matches every address that begins with the rest.
- `"method": "POST"` and `"request_body": "<expanded text>"` also match the request's
  method and body. `"body"` is the response body.
- With `--mocks`, every request stays offline: an unmatched request is logged and
  delivered as `HOST_FAILED_NO_ANSWER`. Without `--mocks`, the computer's network is
  used.
- A TCP exchange of `raw_tcp_send()` is mocked under its address,
  `"tcp://192.168.1.61:5000": { "body": "..." }` or a `"file"` of bytes: its pieces come
  with status 0 and no headers, whatever the mock's `status` or `content_type`; a
  negative `status` is the failure it gets. `"request_body"` matches the bytes sent
  only when they are text: a command with a zero byte in it, as most binary protocols
  have, is matched by the address alone.
  Without `--mocks` the exchange is made on the computer's network by the device's own
  transport, `firmware/main/poller_tcp.c`, with the times the application gave.
- An unreadable or invalid mocks file stops the simulator with a non-zero exit status.
- Mocked redirects are delivered as final responses and are not followed.
- Content-Length comes from the mock's headers, or is -1 when absent or outside
  0..INT32_MAX, HEAD responses included.
- The header starts connected. A `HOST_FAILED_NO_NETWORK` mock crosses out the Wi-Fi
  icon; an HTTP response restores it. Other failures leave the icon as it is.

## Polls

- Polls use the firmware's scheduler: pending requests coalesce, `poll_run()` calls
  within the accepted-call window are deferred, list rounds run item by item.
- Manual polls have no automatic or settings trigger.
- Manifest poll bodies are expanded with current settings at dispatch, including the
  selected `each` item. Nonempty list items are limited to 63 bytes before prefix
  selection. A transport failure ends a list round.
- `network_up` retries requested manifest polls that failed in transport, then
  delivers the intent to subscribed applications. Healthy and never requested manual
  polls stay idle. A broken body after an HTTP refusal is not retried.
- Normalized Retry-After and the 60-second fallback for HTTP 429 defer every
  manifest-poll trigger, counted in uptime. Raw-request responses create no poll
  cooldowns.
- Wall time and uptime are captured when the headers arrive. Moving the clock during
  a response does not restart its cooldown or change its Retry-After date.

## Time zones

- `sim-test` resolves a named `tz` to recurring POSIX rules, from the Settings city
  table first.
- Other IANA names known to the JDK use the current year's offsets and transition
  dates as recurring month rules, as the device page does. Without a pair of annual
  transitions, the current offset becomes a fixed rule.
- The rules apply to past dates too; historical IANA changes are not used.
- Explicit POSIX syntax takes precedence: `UTC-3` and `<+03>-3` mean UTC+03:00;
  `Etc/GMT-1` is an IANA name meaning UTC+01:00.
- At Unix time zero, macOS libc uses UTC+10:30 for the Lord Howe rule, while the
  native checker gives UTC+11. Dates in 2000 are unaffected.

## Not simulated

- A menu of several applications.
- The system API, except `sys_setting_get`, `sys_setting_set`, `sys_setting_range`,
  `sys_time_set`, `sys_draw_logo`, `sys_logo_width` and `sys_logo_height`.
- E-paper refresh timing, sleep, the battery, firmware and recovery updates.
- Wi-Fi loss, address acquisition and deliberate radio cycling.
- The device's 112 KB application area as one arena. The module's 64 KB linear-memory
  limit applies. Check interpreter headroom with the build's memory report and on a
  device.

## Build

- `make` builds for this computer (a C compiler, and Java 21 or later for import
  generation).
- `make platforms` builds what the CLion plugin carries: `build/macos` (arm64 and
  x86_64, on macOS), `build/linux-x86_64` and `build/linux-aarch64` (static, musl,
  cross-built with [zig](https://ziglang.org)).
- Windows is not supported.
