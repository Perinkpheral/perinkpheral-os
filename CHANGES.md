# Changes

Firmware release notes, newest first. Each successful push to `main` publishes a release.
CI uses the matching version section for its notes; otherwise it lists commits since
the previous release. Notes appear on GitHub, in the flasher and on the device's page.

## 0.5.0

- The page sorts the installed applications: the sort pictogram by the "Installed apps" heading takes the tiles, they are dragged by pointer, and a second press sends the whole order in one write. The device keeps it as the menu's order, the system entries keeping their places; `POST /api/apps/order` does the same for any client.
- The header's Wi-Fi icon shows the signal of the access point in one to three bars: three at -67 dBm and above, two down to -77 dBm, one below. A bar changes only when the signal is 6 dB past the boundary, so a signal on a boundary does not refresh the panel. The signal is read when the header is drawn; nothing is woken for it. With the radio asleep the last bars stay; without a network the icon is struck through as before.
- Two icons for applications: `HOST_ICON_SIGNAL_LOW` (one bar) and `HOST_ICON_SIGNAL_MEDIUM` (two bars), beside `HOST_ICON_SIGNAL` (three). An application that draws them declares firmware 0.5.0 as its minimum.

## 0.4.4

- A frame with the world map takes about 0.15 s of the processor instead of 0.73 s: the map no longer divides 64-bit numbers for every pixel (the processor does that in software), reads the world a row of pixels at a time, puts shades and the coastline on eight pixels at a time, and is compiled for speed with drawing. Maps around a place lose the same kind of divisions; they were not timed on the device.
- The interpreter of applications is compiled for speed too: an application that computes its frames, such as donut.c, draws one about 6 % faster.
- The firmware is 17 KB larger; pictures are unchanged.

## 0.4.3

- Rectangles, text, maps and applications' bitmaps are drawn a byte at a time instead of a pixel at a time: a full-screen fill takes about a hundredth of its former time, large text about an eighth. Fitting a long line with dots is about eight times faster. Pictures are unchanged.
- Shorter waits around the panel's reset and after its sleep command, as the controller's datasheet allows: a partial refresh from sleep takes 0.44 s instead of 0.62 s, a fast full refresh 1.73 s instead of 2.0 s. At least 200 ms still pass between the end of one refresh and the next reset, as in Waveshare's sequence.
- An application that saves a value no larger than the one it replaces no longer makes the device read its whole storage partition first.

## 0.4.2

- The panel receives its frames over SPI with DMA: a frame takes 12 ms instead of 0.12-0.24 s, and the processor is free for the network, the application and the buttons during a refresh. Recovery keeps the previous driver.
- While power saving, a refresh for data no longer keeps the device awake 1.5 s after it, and the processor waits at 40 MHz instead of 160 MHz.

## 0.4.0

- Applications can talk to a device that speaks its own protocol over TCP: `raw_tcp_send()` connects to `tcp://host:port`, sends up to 512 bytes, delivers the answer in pieces and closes the connection. The destination and its port are listed in the manifest's `hosts`; a `url` setting accepts a TCP address. There is no TLS and no connection that stays open.

## 0.3.0

- Consecutive GET requests from one application to the same server can share a connection for up to three seconds, avoiding repeated TLS handshakes.

- A notification names its application in the header.
- Manifest: `"notification_timeout"` (whole seconds, 1-3600) dismisses the application's notifications by themselves that long after each is shown. Without it a notification stays until OK or BACK, as before.
- Applications can enable shaded relief, rivers and lakes independently through the existing map flags. Installed applications keep their original land and sea map.

## 0.2.3

- `MANIFEST_SETTINGS_MAX` is 12: an application may declare up to twelve settings. Four places each ask for three - a name and its two numbers - and eight left room for two. A package with more than eight settings needs firmware 0.2.3; the build sets that minimum.

## 0.2.2

- After saving an application's settings, its requests go out at once and its data appears with the first answer. A configured application no longer shows "Not set up"; without data yet it shows "Loading", after a failure the failure.
- After a failed or interrupted request, Perinkpheral OS asks the application's polls again after 1, 5 and 15 minutes, then at their pace; nothing is asked while offline. A failed request no longer blocks an application until its refresh interval passes.
- Manifest: a setting can be `"required": true`; while it has no value, Perinkpheral OS draws "Not set up" in place of the application and does not ask its polls. A poll without `"url"` is a refresh poll: Perinkpheral OS schedules it and the application makes its own requests when it is due.
- An interrupted answer to `http_send()` is delivered as a failure, also to a new instance of the application.
- `app-check` no longer accepts the `network.recovery` exception and checks every application set up from nothing.
- The device page shows the battery-saving screen before device actions when power saving is enabled and the device does not answer. Waking runs the pending action once with the chosen values; leaving the dialog or section cancels it. Firmware uploads already under way keep their update screen.
- Every device font contains the currency signs ¢ £ ¥ € ₽ ₿; other currency signs draw as ¤.
- After the battery runs out, the device shows "Battery low" and keeps it on the panel; a press, or 15 minutes, continues the start.
- The device page's place search lists a place by its name; a name repeated in the results shows its country, and one still repeated its coordinates. The stored value is the name alone.
- The device page shows an application setting's help as a line under its field; it was a tooltip, invisible on a phone.
- Presses made during a full refresh are kept: the input queue holds about nine instead of three.
- An install that runs out of memory while reading the manifest answers "Not enough memory." and can be retried; it said "Invalid manifest.".
- The remove dialog and the manual say that a removed application's settings are kept while there is space: another application that needs it erases them.
- Data of firmware older than 0.2.0 is no longer converted. A device updated from such firmware loses the application stores left in the settings partition; settings with a language the firmware does not translate return to factory defaults; an old catalog source list is dropped.
- The simulator and the host tests run the interpreter with the device's limits: a function the device refuses (more than 256 slots, more than 32 nested blocks) is refused there too.
- 1,864 bytes of RAM less: the deadline table stores its entries packed.
- Versions: PATCH for fixes and small changes, MINOR for backward-compatible changes, MAJOR when compatibility is not promised and an update may need the web flasher or recovery. Catalog applications are `X.Y.Z`: `X.Y` the compatible Perinkpheral OS version, `Z` their own.
- Comments, internal names and the documentation of all repositories rewritten to one vocabulary; commit hooks with strict rules in every repository, run by CI.

## 0.2.0

- The release that freezes the application contract, ABI 3. Acceptance and the endurance run follow before the public release.
- Catalog applications are rebuilt for the frozen ABI 3 contract and firmware 0.2.0. Fresh installations include the rebuilt Weather, Clock, ISS, Calendar, Timer, Stopwatch, Stocks and Air quality packages. Existing installations update applications through the catalog.
- Manifest polls respect server cooldowns across scheduled requests, settings saves, reconnects and `poll_run()`. HTTP 429 without a usable Retry-After delay applies a 60-second cooldown. Reconnection retries transport failures in every power profile without advancing healthy polls.
- Abandoned streamed responses stop downloading when their receiving instance is gone or a document-only consumer has completed with an error or HTTP refusal. Catalog reads and installations wait behind the current poll. Failed-allocation diagnostics include the requested size and memory kind.
- The device page shows manual polls as On request and retains interval descriptions for automatic polls.
- Application errors are translated before the application name is added. The application name is preserved.
- The factory-reset warning specifies that device settings and saved application values are erased; installed applications and their files remain.
- Russian translations cover the missing firmware-update, recovery and application-install errors.
- The device page shows an application's own data - its name, version, hosts, certificate authorities - as it is, never translated.
- Stress measurements on 2026-11-27, using 0.1.101 and local fix builds: 20 heavy clients caused one Wi-Fi transmit-buffer allocation failure and made the page unavailable during the load. Consecutive handlers occupied the main event loop for over 5 seconds and produced task watchdog messages; background handlers delayed application opening to 4.3 seconds. No tested load produced a panic, watchdog reset or unrequested restart. These observations do not establish unrestricted responsiveness or physical power-loss qualification.
- In the same run, an abandoned endless response held the connection for 307 seconds before the cancellation fix. After the fix, the connection was held for 3.5 seconds after long BACK and 1.7 seconds for a document-only poll. A stream still consumed by an application can retain the connection for its 300-second body deadline; connection setup and delivery add to elapsed time.
- ABI 3 is frozen from firmware 0.2.0, its permanent minimum. The 0.1.30 snapshot was a pre-release baseline, superseded by this freeze. Pre-release packages are unsupported; rebuild or update them. Later additions require recorded snapshots and introduction stamps. Incompatible changes require a new ABI.
- Button events use `(button << 4) | action`, with four low action bits. Explicit calendar conversion accepts 1970-2100; current-clock validity and absolute alarms use 2026-2100, with the exact bounds in `sdk/host/time.h`.
- Manual polls start through `poll_run()` and have no startup, settings or periodic trigger. JSON picking validates complete JSON, including UTF-8 and escapes. Complete JSON/XML delivery uses an application-owned buffer; XML queries validate the supported attribute-only subset. Raw request tags span 16 through `INT32_MAX`, separate from poll numbers.
- Text wrapping preserves UTF-8 boundaries. Text fitting supports ellipsis-only results. Charts support fixed ranges and clip values and marks to their rectangle. Geometry queries work in any handler, including load and background delivery; drawing remains restricted to `app_on_draw()`.
- `app_state_load()` distinguishes absent or incompatible state from storage failures. Unreadable durable state must not be overwritten with defaults. Builder, installer and runtime use the same file accounting in whole 4 KiB blocks, including translations and certificates; an incomplete quota census refuses mutation.
- Modules use fixed linear memory sized to their stack and data in one-byte pages, at most 64 KiB. Builder and runtime reject growable or oversized memory. Linear memory, interpreter allocations and contract scratch memory share the 112 KiB application area; satisfying the linear-memory limit does not guarantee that a module fits.

## 0.1.103

- Document-only consumers reject non-2xx responses after headers, without downloading the body.
- The UI kit splits overlong words at UTF-8 character boundaries.
- `tools/perinkpheral stress-run` provides manual device stress tests. `--allow-remembered-change` is parsed as a Boolean flag without consuming the next option; it permits workloads that cannot restore the remembered application.
- First-flash applications use catalog commit `661b523`.

## 0.1.102

- A streamed answer that no application takes any more is no longer read to its end. An answer kept downloading for up to 300 s, and other polls, catalog reads and installs waited behind it, when the application had been left with a button, had stopped, or read only a document that had already failed or been refused. Found by the stress run of 2026-11-27 (docs/testing/stress-2026-11-27.md): an endless answer held the connection for 307 s, now 1.7 s.
- The short-of-memory warning in the log names the size and kind of the last allocation that failed.

## 0.1.101

- An application's memory is now what its stack and data take, at most 64 KB, instead of a fixed 64 KB page, and the application area is 112 KB, down from 144 KB: Perinkpheral OS and TLS get 32 KB of heap back, and what an application does not use for data is room for its code. A module built earlier with a 64 KB memory leaves only 48 KB for the interpreter, so a large application built before 0.1.101 may no longer fit. Rebuilding with this SDK reduces their memory requirement. An application that calls `app_alloc()` declares its arena with `APP_ALLOC_ARENA(bytes)`.
- A first flash carries the catalog applications rebuilt this way, with Calendar 0.6.0.
- The catalog and application installs no longer answer "Device busy" while an application's poll is in progress: they wait their turn behind it. Memory refusals are counted once per refused request, not once per look.

## 0.1.100

- Applications can read elements and attributes from small XML documents using native SDK calls, including a single-pass query for several attributes.
- Applications can declare JSON, XML or raw responses for GET and POST. Without a declared format, the OS uses Content-Type. The SDK can deliver a complete validated document in an application-provided buffer.
- Fresh installations include catalog applications with explicit response formats. On existing devices, update the catalog applications before updating the firmware to preserve JSON field extraction from servers that omit or mislabel Content-Type.

## 0.1.99

- Application requests drop their headers when a redirect moves from HTTPS to HTTP, including on the same host and after an earlier upgrade. HTTP-to-HTTPS upgrades on the same host continue to carry the original headers.

## 0.1.98

- Fresh installations include updated catalog applications. Calendar combines up to four calendars; ISS uses the firmware map; Stocks includes the MOEX certificate authority. Timer, Stopwatch, Weather, Air and the other updated applications improve recovery from network, storage and scheduling failures. Existing installations update applications through the catalog.

- Manifest polls respect server cooldowns across settings saves, reconnects and manual refreshes. A response with Retry-After, or a 429 without a usable delay, also defers sibling polls and stops the current list round. The cooldown lasts for the server delay within the current boot, including when the application unloads.

- Session-allocation failure checks allow overwrites within the last saved length, matching firmware allocation. Applications can reserve their session on focus and update it on blur without a false allocation refusal.

- Application capability checks cover refused saves, session and alarm allocation, notification retries, malformed response fields, HTTP cooldowns and date-aware event times. Application fixtures can declare exact valid response variants, visible errors and narrowly scoped exceptions. The documented `store.identical-answers` exception requires a reason for durable request metadata such as leases; save-refusal recovery and other checks remain enforced.

## 0.1.97

- The header's Wi-Fi icon shows whether the device has joined a network and obtained an address. A server's TLS or HTTP failure no longer crosses it out. While Wi-Fi sleeps between polls, the icon keeps the last connection attempt's outcome.

- Application capability checks carry mocked response headers into streamed and picked answers. Header lookup and fixed metadata share the firmware implementation, including repeated fields and fail-closed aggregate overflow.

- Companion pages receive effective setting defaults, including list defaults, while preserving stored empty overrides.

- SDK builds reject explicit null defaults and validate URL/link authorities and ports like the firmware. Builds warn when estimated interpreter use exceeds 64 KB with a minimum older than 0.1.95; applications needing that arena must declare the newer minimum.

- Contract snapshots require valid introduction stamps for new imports, exports and constants. Only response metadata may grow by appending fields while preserving its recorded prefix and alignment.

- JSON extraction combines surrogate escapes only when adjacent within one string, including across response chunks. Network documentation clarifies skipped list members, first-path ownership, preparation failures and non-2xx status preservation.
- Obtaining a Wi-Fi address immediately retries manifest polls that failed in transport or became due offline, including in power-saving profiles. Healthy polls, HTTP refusals such as 429, invalid answers and certificate refusals keep their pace. List retries coalesce into one round; queued raw requests proceed without replaying failed requests.
- The endurance observer retries failed log and status reads independently after 2, 4 and then at most 5 seconds, with three-second read timeouts. Per-endpoint last success, failure request start, failure detection and recovery timestamps distinguish request latency and retry delay from the observed outage bounds. Existing collectors are unaffected until restarted.
- Untitled application screens can put their screen count beside the connection icon in Perinkpheral OS header, followed by their own left text. The SDK's `app_nav_set_header()` composes both; `app_nav_draw_title()` with no title draws nothing and leaves all content space available. Titled screens keep their existing count on the title's baseline. The host API and ABI 3 are unchanged.

- HTTPS accepts certificates with NumericString name attributes, including MOEX's current certificate used by Stocks. Chain and hostname verification remain required; Stocks also needs its catalog update with the matching certificate-authority root.

## 0.1.95

- Glyph pack uploads check memory for their declared size, compaction buffers and spare heap before allocating. A shortage returns "Not enough memory." on the page.
- A failed application-area reservation at boot is logged and reported by `/api/status` as `app_area_available: false`. Applications show "App memory unavailable." instead of failing without a specific reason; Device shows the area as unavailable.
- Applications have 80 KB for interpreter allocations, up from 64 KB. The application area reserved at startup is now 144 KB, leaving 16 KB less heap for Perinkpheral OS and TLS. The wasm page stays fixed at 64 KB and ABI 3 is unchanged. The build report warns above the new interpreter estimate budget; it does not refuse the application.
- The simulator stops when a supplied mocks file cannot be read or parsed. With mocks supplied, unmatched requests fail with a clear log message and never reach the network.
- Missing-mock diagnostics are logged during main-thread delivery, avoiding concurrent access to the simulator's log.

## 0.1.94

- Maps for applications: `gfx_draw_map()` draws land and sea of the whole Earth (`HOST_MAP_WORLD`) or of a region round a place in the azimuthal equidistant projection (`HOST_MAP_AEQD`, 500 to 25,000 metres a pixel), in two shades and with a coastline; `gfx_map_point()` says which pixel holds a place, `gfx_draw_map_radius()` draws the ring of places at a distance. The land is Natural Earth's 1:10m land (public domain) at one arc-minute, 224 KB in the firmware; it has no borders, no countries, no cities and no names. The simulator and the SDK's stand-in host answer with the same code. The guide has a Maps section.

## 0.1.93

- Applications with several screens switch them with held UP and DOWN, round; short UP and DOWN belong to the screen. The SDK's `sdk/lib/app_nav.h` does it - screens, views opened over them and closed with BACK, and the screen's title with a "2/4" count on its baseline that an application may hide - as a recommendation: an application may handle its buttons its own way. The guide has a Screens section. About switches its two screens with held UP and DOWN too.

## 0.1.92

- Non-2xx picked responses retain their HTTP status, with values only when the complete response passes the picker's structural checks. These checks do not validate the full JSON grammar. A 2xx response that fails them returns `HOST_FAILED_NO_ANSWER`; size and timeout failures retain their specific errors. Previously, non-JSON refusal bodies also became `HOST_FAILED_NO_ANSWER`, preventing applications from distinguishing HTTP refusals from transport failures. The simulator and the SDK's stand-in host use the same behavior.

## 0.1.91

- The panel is cleaned with a full refresh 24 hours (Forced refresh) after the last full refresh, however often the picture changed: before, every partial refresh put the cleaning off, so a screen with a clock in its header was never cleaned until another application was opened. The cleaning uses the normal waveform, which clears the panel better than the fast one.
- A manifest host with a port that is not a number from 1 to 65535 is refused; before, a long port overflowed the parser (found by fuzzing).

## 0.1.90

- The device page draws its own scroll bars, lists and date picker in ink on paper, where the browser showed its system's; on a touch screen a list keeps the phone's own chooser. The Network pane looks for networks as it opens.

## 0.1.89

- The device page saves a screenshot: Device > Screenshot downloads what the screen shows as a PNG. The picture is `GET /api/screen` in every build, apart from the development tools, which no longer have `/api/dev/screen`; `tools/perinkpheral shot` and `serve` use the new route, so they also work with release builds.

## 0.1.88

- The device calls its own system "Perinkpheral OS" where it said "firmware": the update question, the start and check screens of recovery, the message of an application that needs a newer system on the device and on its page, and the About row. The update question no longer fits the large font and is set in the regular one.
- The Ink mascot is recorded as a concept in `docs/concepts/ink.md`; nothing ships with it.

## 0.1.87

- An update through recovery no longer loses the network while the device asks for OK. Recovery stops reading the image until OK; with the unread image waiting, the device lost the access point about 25 seconds later and the update was lost. Received frames are now copied out of the Wi-Fi driver at once, in recovery and in the main firmware. Recovery reaches devices through the web flasher's Keep data or USB.

## 0.1.86

- Wi-Fi: an access point that would not let the device in - a mesh node with a node restriction, one that never answers - is passed over for another point of the same network; before, every attempt went back to it, the update's probation gave up after three minutes and the device stayed in recovery. Recovery chooses its point the same way; it reaches devices only through the web flasher's Keep data or USB.

## 0.1.85

- Testing: a plan for an unattended agent.

## 0.1.84

- Three new icons for applications: Layers, Progress and Cube (HOST_ICON_LAYERS, HOST_ICON_PROGRESS, HOST_ICON_CUBE).

## 0.1.83

- A fresh install from the web flasher starts the firmware by itself and shows the setup screen; BACK in recovery is needed only after Keep data.
- Jersey's Cyrillic is the set accepted on the device: Ы and ы with the stem closer, ь with a larger counter, a new б at the title size.
- The device's page lists applications that are not installed first in the Catalog, the installed ones last.
- The time setting on the device's page says Automatic, as on the device, on one line.

## 0.1.82

- Update all appears on the device's page from two updates, as Install and Update show a single one.
- The documentation is read against the code: the guide, the specification, the API, the manual and every README corrected.
- Application builds refuse an empty data file, which the device would not install.
- SDK: text helpers write nothing into a zero-sized buffer; an upward fixed-point rescale that does not fit returns 0.
- The simulator accepts an empty stored value in a template, as the device does.

## 0.1.81

- A new image whose probation record could not be read or written still goes through probation instead of running unconfirmed.
- The rescue access point is started again when a first attempt fails, so a device with a wrong password stays reachable.
- A long BACK opens the menu even when presses pile up during a refresh.
- An application's own file named like an internal staging file is no longer deleted on reload.
- A short memory shortage while listing catalog sources can no longer make Save delete the added sources.
- Another site in the browser can no longer start Wi-Fi scans on the device.
- A malformed application module is refused at load instead of hanging it.
- A streamed answer cut off by a reload or a settings save is never delivered to a new instance or mistaken for another answer.
- A finishing installation no longer resets the default application being chosen on the page; a link to an application does not reopen it after leaving for Settings.

## 0.1.80

- Icons that are symmetric by their subject are exactly symmetric at every size; the set is redrawn in 11, 22 and 44 cells.
- Jersey: Cyrillic and Kazakh letters told apart from each other and from digits; a narrow zero, a footed one and a flat-topped three.
- Panel screens polished: centred single values, notices, footers and Russian wording that fits.
- Device page: a setting that stays on is a checkbox; checkbox marks and icons are centred at every pixel ratio.
- A user manual in English and Russian is attached to every release.
- Manifest polls support request methods and templated bodies, with the firmware minimum computed by the build.
- Failed firmware rejection restarts into recovery after bounded metadata-write retries.
- Wi-Fi reconnects after scans despite repeated radio requests from button presses.
- The rescue access point opens after two minutes without an address, including DHCP failures.
- Memory pressure interrupts web downloads without reusing their active sessions.
- OK confirmation survives background delivery and unrelated button presses.
- Releasing BACK after a switching chord no longer reaches the destination application.
- Application time limits cover bulk memory work and late returns without slowing ordinary loops.
- Applications with colliding package IDs are refused; queued requests retain their original owner.
- Removing an application during installation no longer races code-storage admission.
- Failed settings saves keep credentials safe when changing an application's server.
- Oversized and unreadable app settings remain protected while other applications stay accessible.
- Reloading Wi-Fi settings clears a password drafted for another network.
- Saving manual time sets the clock to the edited time or the browser's current time.
- Installation refuses certificate authorities that were not approved for the downloaded package.
- Overlapping Control reads cannot replace a newer frame with an older one.
- Catalog failures preserve source priority while earlier sources remain installable and updatable.
- Browser confirmations wait their turn so one answer cannot approve two actions.
- App settings stay disabled through saving and reloading to prevent duplicate saves and lost edits.

## 0.1.79

- A daily refresh that fails is tried again a minute later, so a screen nothing redraws does not
  stay damaged.
- A press made while the next notification or question was still being drawn no longer answers
  it.
- After switching applications with BACK held, presses sent by the development tools act again.
- Changing catalog sources drops outdated offers and queued installs before source indices can change.
  Saving explains when it waits for an install; a refused save keeps the edited source rows.
- Settings fail to load cleanly when memory runs out instead of returning incomplete values.
- Saving app settings preserves a form opened for another app while that save was pending.
  A reopened form for the saved app closes after reloading to avoid saving stale values again.
- A catalog entry with a malformed firmware minimum no longer stops the catalog from rendering.
- Simulator reloads discard pending requests and answers from the previous run.
- Simulator requests use current credentials and recheck destinations before sending.
- Application builds reject setting defaults the device cannot load.
- Application packages are checked against installer file and manifest limits.
- Fixed-point division rounds large ratios without losing precision.
- Ordinary CMake application builds refresh changed strings and pictures.
- Publishing recognizes the official Perinkpheral application repository.
- Binary PBM pictures keep raster bytes that resemble comments or whitespace.
- A server that sends its answer a byte at a time no longer holds the device's one request,
  and the radio, past the request's time: the connection is closed when the time is up, in the
  middle of a read too.
- Wi-Fi that does not start again after power saving stopped it is tried again every 5 seconds
  while it is wanted, instead of staying off until a restart.
- Every poll of 24 installed applications with four polls each is scheduled; polls past the
  32nd never ran.
- `poll_run()` asked again within a second from its poll's own answer runs when the second is
  up, not a whole period later.
- A module cut short by a loss of power while it is written into the code partition can no
  longer be taken, by what its body holds, for another application's module.
- A catalog entry that names a file twice is refused before anything is downloaded; it leaked
  memory at every install.
- A first installation that fails leaves no empty folder behind; those left before go at the
  next start.
- An update of an application that writes files counts the files it keeps with the package's
  against its 32 KB.
- The page answers while a slow source is read for the catalog; an install meanwhile is told
  "Device busy." and tried again, as during another install.
- An application's setting saved empty opens empty, not with its default.
- An application's handler is stopped at 3 seconds also when it spends them in calls to
  Perinkpheral OS: the clock is looked at after every call, not once in a thousand of them.
- An application that loops while it loads is stopped once, not given a second 3 seconds.
- An application that writes files cannot rewrite its manifest's translations or the
  certificate authorities its manifest names.
- An application whose translation cannot be read is listed on the page in English instead
  of emptying the list of installed applications.
- A notice posted while a long BACK leaves an application waits for the next press, as
  notices that were showing already did, and does not open over the menu.

## 0.1.78

- A new firmware with no network stored is confirmed only when its setup access point is really
  up, not when it should have been.
- A new firmware whose confirmation cannot be written restarts into recovery instead of staying on
  probation and refusing every update.
- Recovery gives back what a failed start of an upload took.

## 0.1.77

- BACK held with UP or DOWN switches applications even when the whole chord is made while the
  screen refreshes: the queue of presses keeps places for releases and never drops one, so no
  hold has to be guessed over.
- Language on the device's page offers the glyph packs again once the device is back on its
  network.
- A first flash never carries an application whose manifest the device would not read, and an
  image built after preinstallation was turned off and on again is not empty.

## 0.1.75

- The button caps print face down: the face a finger touches is the first layer, flat and
  the same as the frame's face.

## 0.1.74

- The log no longer reports a lost network when power saving turns the radio off; a joined or
  lost network is logged with its access point and signal, and the status has the signal.

## 0.1.73

- A device flashed from scratch comes with Weather, Clock, ISS, Calendar, Timer, Stopwatch,
  Stocks and Air quality installed, in place of Hello, the SDK's sample. They are ordinary
  catalog applications: they can be removed, and they are updated like any other.
- A long press of BACK is not lost when the device was too busy to notice the button being
  released, and UP and DOWN no longer switch applications after it.
- With Wi-Fi off and power saving on, an application is told there is no network at once.
- Sources saved while the catalog is being read are read again from the new list.
- A request to the device that names no network is refused instead of being asked about.

## 0.1.72

- An application's info names a host taken from the user's own list as "Set by the user".
- The application guide is printed at its own size: the cover reaches the page's edges and the
  text is 9 pt again. One row wider than the page had shrunk the whole document to 91%.

## 0.1.71

- A catalog entry the page cannot draw no longer stops the page, now or at the next visit.
- Enter in a source's address saves it. Save does nothing when the sources were not read.
- An empty network name sent to the device asks "Forget network?" on its screen.
- A time set by hand within two seconds of the old one is shown at once too.

## 0.1.70

- The page opens faster again: a browser that already has it is told so and does not fetch it anew.

## 0.1.69

- The firmware's repository is now Perinkpheral/perinkpheral-os, and releases are fetched from
  its address. A device with an older firmware is updated once by uploading the image in recovery.
- The page says what it waits for: Loading..., Empty., or Could not load. with Refresh, in every
  section, in the log, the sources and the glyph packs. The catalog is no longer blank while
  the sources are read, and the forms of Settings appear once the device has said what is set.
- The page is usable sooner: the installed apps no longer wait for the list of removed ones, the
  catalog shows what it had at the last visit while the sources are read - nothing is installed
  from it until they answer - and the glyph packs are asked for when Language is opened.
- A source's address is shown whole in Sources, on as many lines as it takes. The buttons of a
  dialog stay at its bottom edge when the dialog is taller than the screen.

## 0.1.68

- On a phone the page's menu and the tabs of Settings show every section: they take
  another row instead of scrolling sideways.

## 0.1.67

- The enclosure's frame print file names its parts, Frame and Logo, and puts the lettering on
  the second filament. No change to the firmware.

## 0.1.66

- Forget network turns Wi-Fi off: no setup access point, and the device starts with its
  default or last application, or the menu. The clock keeps running and can be set by hand.
- With Wi-Fi off, Settings > Wi-Fi has Connect to Wi-Fi: the device restarts with its setup
  access point and the setup screen. Joining a network there turns Wi-Fi on again.
- A new device and a device after a factory reset start with the setup access point, as before.
- System API: `SYS_WIFI_OFF` is the Wi-Fi state while it is off; `sys_run(SYS_DO_WIFI_SETUP)`
  turns it on again. `SYS_DO_FORGET_NETWORK` with no network stored returns
  `HOST_ERR_NOT_FOUND` and does not restart.
- The setup access point names its page in the DHCP lease (option 114), for phones that
  read it.
- The device's page on a phone: rows fold instead of leaving the screen, in both languages.

## 0.1.65

- A poll whose address setting was saved empty is no longer attempted.

## 0.1.64

- A long press of BACK opens the menu when the button is released. BACK can be held for
  any time before UP or DOWN switches applications; releasing it after a switch does nothing.
- In the menu BACK with UP or DOWN no longer opens an application.
- An application left with BACK and UP or DOWN is as it was when it is switched back to.
  A short BACK calls `app_on_back` when the application exports it; otherwise it returns to the menu.
- The header shows a time set by hand, or a changed time zone, at once.

## 0.1.63

- Hold BACK and press UP or DOWN to open the previous or next application in the menu's
  order, without the menu. System pages are skipped.

## 0.1.62

- Redrawn icons: wind, mask and pollen (a flower), at every size, with one line weight.

## 0.1.61

- One session for where the user is: `session_set` / `session_get` keep up to 1024 bytes,
  allocated when first set. `scene_state_set` / `scene_state_get` are removed; ISS and Life
  use the session and need this firmware. Update them from the catalog after updating.
- `contract check` refuses a call that is not recorded in the ABI snapshot;
  `screen_set_inverted` is now recorded.
- "Check for updates" asks the Perinkpheral organization's repository.

## 0.1.57

- Offer English and Russian from the firmware's language list; the device page
  uses that list directly. Reject unsupported language settings without losing
  saved Wi-Fi when upgrading from a version that accepted them.

## 0.1.54

- Applications can invert their whole screen, including the header and bottom margin.

## 0.1.52

- Use Perinkpheral OS consistently in the SDK guide, architecture documentation
  and developer tools.

## 0.1.51

- Let applications read HTTP response headers for authentication with local services.
  Existing applications remain compatible.

## 0.1.50

- Queue individual app updates and Update all together, with immediate progress
  notices and a result for each app. Repeated clicks do not duplicate an install,
  and one failed update does not stop the remaining apps.
- Leaving the page drops updates that have not started; returning from the
  browser cache refreshes the list without replaying an installation.
- Describe perINKpheral as a specialized operating system for e-paper devices.

## 0.1.49

- Do not offer older stable app versions from a stale catalog as updates.
- Label the last restart cause as Reset reason.

## 0.1.48

- Show Update all whenever at least one app update is available.
- Raise the ESP locating stops by 0.5 mm and refresh the enclosure print files.

## 0.1.47

- Show installed app capacity as a thin bar below the heading.

## 0.1.46

- Fix the app auto-update switch reporting "Invalid value."
- Place the logging switch to the right of the log level.

## 0.1.45

- New app installations open on the device. Updates keep the current screen.
  Manual updates report each app and its installed version.
- Optional daily app updates run on the device without an open browser.
- App catalogs display authors. Perinkpheral is reserved for the official source.
- Network settings can scan nearby Wi-Fi networks. Recovery now serves a captive portal.
- Logging has its own settings tab, with an enable switch and a saved severity level.
- Device-page layout, language choices, file selection and dependency credits are corrected.
- Device Settings groups appearance options, wraps lists, and confirms restart and reset.
  About links to the project portal.

- Hide the OTA partition slot from the device page and About screen. The last-fault
  field shows only its cause.

- Limit Wi-Fi transmit power to 15 dBm for the next stability experiment. This is
  a mitigation under test, not a confirmed fix for the observed watchdog resets.
- Interrupted application updates stay hidden until their files are consistent.
  Storage failures preserve cached modules and settings awaiting migration.
- Concurrent list polls finish every item. Temporary memory pressure no longer
  causes a delayed restart after the heap has recovered.
- Wi-Fi accepts full-length network names and 64-character hexadecimal keys.
- Application builds refuse source folders as output; catalogs reject duplicate
  application names. IDE-generated headers are isolated by application path.
- SDK tools can publish an application catalog to the developer's own public
  GitHub repository with `publish <folder> --repo owner/repository`.
- Releases include enclosure files and the exact firmware symbols for crash reports.

## 0.1.38

- Normal firmware updates keep a single preparation screen until the confirmation
  question, without flashing access-point or device-page instructions in between.
- Manual recovery and failed startup show recovery immediately. Saved Wi-Fi gets
  time to connect before access-point instructions appear. A stalled update exposes
  connection help after 30 seconds.
- This screen fix changes both main and recovery. Existing devices need a USB
  recovery update; an ordinary OTA updates main only and cannot replace recovery.

## 0.1.35

- Independent recovery replaces the second full firmware slot. Main firmware now has
  2 MiB, an additional 576 KiB. Settings, applications and their storage keep their
  existing partition addresses and sizes.
- Existing devices require a one-time USB migration: choose Keep data in the web
  flasher. Ordinary OTA cannot change the bootloader or partition table. Press BACK
  after migration to start the installed firmware.
- Network updates enter recovery and ask for OK on the device. Recovery uses the same
  notices, icons, buttons and saved language as the main interface. It reads settings
  and installed glyphs without modifying their partitions.
- A failed or interrupted update can be replaced from recovery. There is no automatic
  return to a previous full firmware image. Hold BACK for three seconds during reset
  to enter recovery; its page is also available on the perink-recovery Wi-Fi network.
- The browser and CLI wait for the intended image to complete its startup checks.
  CLI upload connections are renewed across the recovery reboot.
- Large installed-app lists are streamed within the heap budget. Catalog downloads
  check TLS memory before starting, and malformed glyph bitmap lengths are rejected
  before alignment arithmetic.

## 0.1.34

- Applications can keep up to 1024 bytes of temporary scene state in RAM through
  `scene_state_set` / `scene_state_get`. This preserves game boards across background
  deliveries without flash writes; the existing 128-byte session remains independent.
- A settings change discards unfinished manifest poll responses from the previous
  settings and releases their background instance. Explicit HTTP requests retain
  their terminal callbacks.
- The gas icon uses clean geometric nodes and bonds at all three sizes.

## 0.1.30

- ABI 3 is the first frozen application contract. ABI 2 packages are refused with
  "Update the app." Reinstall the rebuilt catalog applications; their patch versions rise.
  Firmware and ABI versions are independent. Before the first public release,
  authorized ABI 3 changes may break existing packages; compatibility with
  pre-release builds is not guaranteed.
- Queued destinations are authorized again before sending, from the same application KV
  view that fills their headers. A settings change cannot send new credentials to a stale
  destination. Disallowed queued requests fail instead of moving to another server.
- System access exposes only the explicit settings surface of the web page. Internal and
  unknown keys return `HOST_ERR_NOT_FOUND`; `sdk/host/sys.h` documents every public key.
- Install/update notifications remain pending after a load failure and are consumed before
  entering a loaded callback, including one that traps. Package identity includes both
  module and manifest, independently of version-string ordering.
- Headers specify binary layouts, pointer lifetimes, buffer/error rules, streamed failures
  and rendering precedence. Calendar accepts its opening marker across arbitrary pieces.
- Tools check actual Wasm function types and an append-only recorded contract, and host
  tests run frozen Probe, Hello and Settings packages, translations and saved Hello state.
  The ABI 3 firmware floor is 0.1.30. The build takes the maximum of this floor,
  later introduction stamps and the manifest's explicit minimum. Fixture hashes are
  checked separately in `sdk/abi/3/fixtures.txt`; `sdk/abi/3.txt` records only the contract.
- Status exposes `supported_abis`. Install, Update and Update all use the same ABI and
  firmware compatibility check; catalog metadata comes from the packaged manifest.
- CI builds both guide PDFs and the glyph packs and attaches them to each release.
  It checks committed generated files, PDF text, guide limits, Russian translation
  completeness and the API route list.

## 0.1.26

- A setting may be `"hidden": true` in its manifest: written through the device API,
  left off the device page's form. HA Companion's server and token are, set by the Home
  Assistant integration.

## 0.1.25

- The Catalog shows the installed applications too: Installed, or Update when a source has
  another version. Installed apps has Update all when there is more than one update.
- Time: date and time follow synchronization while Network time is enabled; otherwise
  the fields are editable. The same form includes the time zone, time server and Save.
- "Factory reset" in Russian is "Сбросить к заводским настройкам".

## 0.1.23

- `answer_info(response, capacity)` copies a bounded prefix and returns the bytes written.
- `poll_set_interval` rejects values outside 10..86400 seconds; 0 forgets the code override
  and restores the manifest or setting. Storage failures are reported; an unchanged pace
  keeps its deadline. Code overrides remain in effect across restarts and settings saves.
- `sys_app_remove` queues one removal until the handler returns and refuses a second with
  `HOST_ERR_NO_SPACE`; success means queued, not completed.
- `time_from_local(parts, unix_time)` returns a status separately from the moment. Skipped
  local times move forward by the clock-change gap; repeated times use the earlier occurrence.
- `gfx_draw_icon` takes `(x, y, icon, cell)`, like the other drawing calls.
- `HOST_ALARM_REPEATING_MAX` names the device's 24 shared repeating-alarm slots. One
  application may use several; none are reserved per application.
- `screen_request` remains void: decided after delivery, refused within 30 seconds of a press,
  over a question, or within 30 seconds of the last grant. Refused requests are not retried.

## 0.1.21

- An application keeps where the user was in it - the page, the row, a value half set - when
  another application's data or a question of the device takes its place for a moment, and
  comes back to it. Settings, Calendar and HA do; it is gone when the application is left,
  opened anew from the menu, or the device restarts.
- A question is answered only by an OK pressed once it is on the screen: a press meant for the
  screen before it, or made while the panel was still drawing, no longer answers it.
- An application in the background no longer takes the screen within 30 seconds of a press, or
  over a question. After a long BACK, the notifications that wait show at the next press.
- Lists stand still while the selection moves inside them; a long UP or DOWN moves a page. In
  the date and time a long press steps far: minutes by ten, days by a week.
- Settings: power saving and the menu's timeout are chosen with Save and Cancel; the time zone's
  city and the default application from a list; Buttons says what holding a button does. The
  page's title in the header is no longer covered by another application's status.
- For developers: the contract is written by subject (`sdk/host/`), with `host_api.h` including
  it all; `session_set` / `session_get` and `app_session_save` / `app_session_load`;
  `HOST_REDRAW_QUESTION`; `app_draw_cells` draws cells in one size; `app_state_save` says
  whether it stored; a repeating alarm for every application the device holds.

## 0.1.20

- Fixes found by a review of the whole project. An application with system access that
  removes the one waiting under it no longer brings the device down; the removal takes effect
  once its handler returns.
- Data: incomplete JSON responses are rejected. Slow responses time out even while
  bytes continue arriving; lists that cannot fit return a memory error. `poll_run` is
  held to once a second, and a long list of one application lets the others' polls in.
- An alarm of another application in the middle of an answer taken in pieces ends it as a
  press does, and the poll is asked again soon.
- Installing: what a failed try left is cleared first; an application that writes files is
  held to its 32 KB; a server left at its default counts when the address is changed.
- Settings: Apps lists the applications in the order of their titles in the device's
  language; the date and time are set in one step.
- The device's page: Control's buttons no longer report an error; the log knows a restart
  and keeps its clock right; names of the device and the network stay as written; on a
  phone the facts and the file chooser fit the width; the build date and faults are said in
  the page's language.
- The development tools' Run opens the application even when another is the default.

## 0.1.19

- The time zone is chosen by a city on the device's page too, from the list the device has;
  "Custom" takes a POSIX string. Detect finds the browser's city by its zone's name.
- Firmware is a section of its own: what is installed, OTA with a newer release's notes on the
  screen, and Custom firmware. Device keeps what the device is, and restart and reset.
- New defaults enable fast refresh and the header clock and disable full refreshes
  based on the partial-refresh count. Initial, screen-switch, keep-alive and
  explicitly requested cleaning refreshes remain full. Saved settings are retained.
- An application may say what it does: `description` in its manifest, a line of up to 95
  characters, translated as its title is. The catalog shows it with the title in the page's
  language, and so does what an application is; every official application has one, in
  English and Russian.
- Installed apps and the Catalog are two sections: the catalog has a search over it, what the
  sources have in columns, and the sources' gear beside its name.
- The status says whether the firmware has the development tools: the page no longer asks a
  release for its screen, and its log no longer says "not found" for it.
- Custom firmware is one line: the file, and Install at its end.
- The log is a section of its own: a window as tall as the screen, a line a row with its time
  of day, a search, warnings and errors marked.
- The cities are in the device's language, on the device and on the page, sorted by the names
  shown; the city chosen is one setting, so both show the same one of those that share a zone.

## 0.1.18

- The device's page speaks the device's language - English or Russian - in the terms the device
  uses itself; the status's time is in it too.
- The page's firmware is two parts, OTA and Custom firmware. While an update is under way a
  screen over the page counts the time and says what is going on, finds the device when it is
  back and reads the page anew.
- About is Credits, as on the portal: the project, what the firmware is made with, the
  typefaces.
- The confirmation of a new firmware is logged by its number, not "UNKNOWN ERROR".

## 0.1.17

- The device's page answers while the device waits for OK on its screen, and while it installs
  an application or fetches a firmware: those requests wait on a task of their own. Another
  one meanwhile is answered "Device busy." at once.
- A server that sends its answer a byte at a time no longer keeps the device's one connection:
  values are read within a minute, an answer in pieces within five, or the application is told
  of a timeout.
- The device restarts after ten minutes of continuous memory refusals for requests.

## 0.1.16

- The device's page no longer stops answering after a while. The web server was promised
  seven connections of the device's ten sockets, where its own three, the setup name server's
  and a poll's left five: a browser that kept a few open left none for the next, and the
  oldest was never let go. The device has twelve sockets now and the page seven, the oldest
  closed for the next.

## 0.1.14

- The device's page shows what a release brings when it offers the update.
- Every push is built: the firmware for release and for debugging, the host tests, the
  applications in the simulator against pictures that were looked at and kept, and the size of
  the image against the last build of `main`.
- Every push to `main` is a release, its version raised by itself.
- The web flasher writes any release, for release or for debugging.
- The firmware and SDK tools use Kotlin on Java 21 or later. This release removed
  their Python implementations. `tools/perinkpheral console` reads the device's
  console over USB.

## 0.1.13 - 2026-11-17

- Perinkpheral OS's settings are a store by key. Settings on the device and the device's page write the
  same keys by the same rules, and any application with system access may too
  (`sys_setting_get`, `sys_setting_set`, `sys_setting_range`).
- An application cannot remove itself.
- The mark is six cells by six; the icons of no signal, thunder and play are drawn anew, and info,
  gauge and battery are rounder and plainer.
- A notice's icon stands by what is drawn of it, in the middle of the text.
- The device's page: an update the firmware is too old for says so on the application's tile;
  on a phone the tabs of Settings are one row.
- An install the firmware is too old for is answered 409.

## 0.1.12 - 2026-11-16

- Moving a row of the menu: UP, OK and DOWN along the bottom, no words; a long BACK puts the row
  back. An application removed forgets its place in the menu.

## 0.1.9 to 0.1.11 - 2026-11-16

- Menu rows can be reordered. Hold OK to select a row, use UP or DOWN to move it,
  press OK to save, or BACK to cancel. Settings and About can also be moved; the
  device page uses the same order.

## 0.1.8 - 2026-11-16

- An application says the oldest firmware it runs on, worked out from the calls it makes; the
  device does not start or install one made for a newer firmware.
- Jersey has Cyrillic, every letter at every size.
- The icons are drawn by hand at eleven cells; text is centred by its ink.
- The device's page has Control: the screen and its buttons.

## 0.1.7 - 2026-11-16

- The device's page in the portal's manner: Departure Mono, the mark, tiles with icons, the screen
  in a frame of wood, one column on a phone.

## 0.1.6 - 2026-11-16

- What every application wrote for itself is in the SDK's library: dates, paces, places, the
  short weekday.
