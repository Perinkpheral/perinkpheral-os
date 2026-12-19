/* SPDX-License-Identifier: MIT
 * The device's own settings, one tab each: general, time, display, network, language. */
"use strict";

let settings = {};

/* The browser's time zone as a POSIX TZ string, the form the device understands: found by
 * asking the browser where this year's clock changes are. */
function posixZone() {
  const QUARTER_HOUR = 15 * 60 * 1000, year = new Date().getFullYear();
  const offsetAt = time => -new Date(time).getTimezoneOffset();  /* minutes east of UTC */
  const pad = number => String(number).padStart(2, "0");
  const name = minutes => {
    const size = Math.abs(minutes), rest = size % 60;
    return "<" + (minutes < 0 ? "-" : "+") + pad((size - rest) / 60) + (rest ? pad(rest) : "") + ">";
  };
  const clock = (minutes, sign) => {
    const size = Math.abs(minutes), rest = size % 60;
    return sign + (size - rest) / 60 + (rest ? ":" + pad(rest) : "");
  };
  /* POSIX counts the other way: hours to add to local time to get UTC. */
  const zone = minutes => name(minutes) + clock(minutes, minutes > 0 ? "-" : "");

  const changes = [];
  const start = Date.UTC(year, 0, 1), end = Date.UTC(year + 1, 0, 1);
  for (let time = start + QUARTER_HOUR; time < end; time += QUARTER_HOUR) {
    const before = offsetAt(time - QUARTER_HOUR), after = offsetAt(time);
    if (before !== after) changes.push({ time, before, after });
  }
  const isYearlyPair = changes.length === 2 && changes[0].before === changes[1].after &&
                       changes[0].after === changes[1].before;
  if (!isYearlyPair) return zone(offsetAt(Date.now()));

  /* "the last Sunday of March at 2": month, week of the month (5 is the last), day of the week. */
  const rule = change => {
    const wall = new Date(change.time + change.before * 60 * 1000);
    const month = wall.getUTCMonth() + 1, day = wall.getUTCDate();
    const daysInMonth = new Date(Date.UTC(year, month, 0)).getUTCDate();
    const week = day + 7 > daysInMonth ? 5 : Math.ceil(day / 7);
    const minutes = wall.getUTCHours() * 60 + wall.getUTCMinutes();
    return "M" + month + "." + week + "." + wall.getUTCDay() + (minutes === 120 ? "" : "/" + clock(minutes, ""));
  };
  const toSummer = changes.find(change => change.after > change.before);
  const toWinter = changes.find(change => change.after < change.before);
  const summerIsOneHour = toSummer.after - toSummer.before === 60;
  return zone(toSummer.before) + name(toSummer.after) +
         (summerIsOneHour ? "" : clock(toSummer.after, toSummer.after > 0 ? "-" : "")) +
         "," + rule(toSummer) + "," + rule(toWinter);
}

/* The forms are available once the device has reported its settings: an empty form would be saved as it stands. */
function drawSettingsState() {
  if (stateOf("settings") === "ready") byId("settings-state").replaceChildren();
  else sayState(byId("settings-state"), stateOf("settings"), loadSettings);
}

async function loadSettings(options, redraw = true, preserveSettings = false) {
  let next;
  try {
    next = await reading("settings", () => ask("/api/settings", options));
    if (!preserveSettings) settings = next;
  } finally {
    if (!preserveSettings) drawSettingsState();
  }
  if (preserveSettings) return next;
  setLanguage(settings.language);
  for (const key of ["device_name", "ntp_server", "refresh_min_data_s", "refresh_keepalive_h"])
    {byId(key).value = settings[key];}
  /* A device with no zone set is offered the browser's zone. */
  if (settings.tz === ZONE_NOT_SET) showZone(detectedZone());
  else showZone({ tz: settings.tz, city: settings.tz_city });
  const fullEvery = byId("refresh_full_every");
  /* A value missing from the list (set some other way) gets its own line. */
  if (![...fullEvery.options].some(option => Number(option.value) === settings.refresh_full_every))
    {fullEvery.append(make("option", { value: settings.refresh_full_every,
                                      textContent: t("Every {0} updates", settings.refresh_full_every) }));}
  fullEvery.value = settings.refresh_full_every;
  byId("dither").checked = settings.dither;
  byId("font").value = settings.font;
  byId("refresh_fast").checked = settings.refresh_fast;
  byId("header_clock").checked = settings.header_clock;
  byId("time_auto").setAttribute("aria-pressed", String(Boolean(settings.time_auto)));
  byId("auto-update-apps").setAttribute("aria-pressed", String(Boolean(settings.app_auto_update)));
  byId("log_enabled").setAttribute("aria-pressed", String(Boolean(settings.log_enabled)));
  byId("log_level").value = settings.log_level;
  byId("log_level").disabled = !settings.log_enabled;
  byId("power_saving").value = settings.power_saving;
  const idle = byId("menu_idle_min");
  if (![...idle.options].some(option => Number(option.value) === settings.menu_idle_min))
    {idle.append(make("option", { value: settings.menu_idle_min, textContent: t("{0} min", settings.menu_idle_min) }));}
  idle.value = settings.menu_idle_min;
  byId("password").value = "";
  byId("ssid").value = settings.wifi_ssid;
  showWifiNetworks([], settings.wifi_ssid);
  byId("hostname").value = settings.hostname ? settings.hostname + ".local" : "";
  byId("language-choice").replaceChildren(...(settings.languages || []).map(
    language => make("option", { value: language.code, textContent: language.name })));
  byId("language-choice").value = settings.language;
  drawClock();
  drawDefaultApp(settings.default_app || "");
  drawStatus();
  if (redraw) drawTiles();
  scheduleReachability();
  return next;
}

/* None, and every application there is; a removed application stays in the list while it
 * is the choice, so saving the form does not change it. */
function drawDefaultApp(chosen = byId("default_app").value) {
  const select = byId("default_app");
  const apps = installed.map(have => ({ value: have.name, textContent: have.title }));
  if (chosen && !installed.some(have => have.name === chosen))
    {apps.push({ value: chosen, textContent: chosen });}
  select.replaceChildren(make("option", { value: "", textContent: "None" }),
                         ...apps.map(app => make("option", app)));
  select.value = chosen;
}

function saveSettings(formId, read) {
  byId(formId).addEventListener("submit", async event => {
    event.preventDefault();
    if (await send(event.submitter, "/api/settings", post(read()))) {
      await loadSettings();
      loadStatus();
    }
  });
}

saveSettings("general", () => ({ device_name: byId("device_name").value,
                                 default_app: byId("default_app").value,
                                 menu_idle_min: Number(byId("menu_idle_min").value),
                                 power_saving: Number(byId("power_saving").value) }));
/* The time pane is saved whole: the zone, the time server, whether the network's time is
 * taken, and, when it is not, the typed time or the browser's current time. */
let clockTyped = false;
const isNetworkTime = () => byId("time_auto").getAttribute("aria-pressed") === "true";
byId("time-zone").addEventListener("submit", async event => {
  event.preventDefault();
  const networkTime = isNetworkTime();
  const typed = clockTyped ? new Date(byId("clock-value").value).getTime() : null;
  const options = post({ ...chosenZone(), ntp_server: byId("ntp_server").value, time_auto: networkTime });
  const isSaved = await deviceAction(() => busy(event.submitter, async () => {
    if (!networkTime && typed !== null && isNaN(typed)) throw new Error("Invalid value.");
    await ask("/api/settings", options);
    /* An untouched field is the browser's time at the moment the clock is sent. */
    if (!networkTime) await ask("/api/clock", post({ unix: Math.round((typed ?? Date.now()) / 1000) }));
  }));
  if (isSaved) {
    clockTyped = false;
    await loadSettings();
    loadStatus();
  }
});
saveSettings("display", () => ({
  refresh_full_every: Number(byId("refresh_full_every").value),
  refresh_min_data_s: Number(byId("refresh_min_data_s").value),
  refresh_keepalive_h: Number(byId("refresh_keepalive_h").value),
  dither: byId("dither").checked,
  font: Number(byId("font").value),
  refresh_fast: byId("refresh_fast").checked,
  header_clock: byId("header_clock").checked,
}));
byId("log_enabled").addEventListener("click", () => {
  const enabled = byId("log_enabled").getAttribute("aria-pressed") !== "true";
  byId("log_enabled").setAttribute("aria-pressed", String(enabled));
  byId("log_level").disabled = !enabled;
});
saveSettings("logging", () => ({
  log_enabled: byId("log_enabled").getAttribute("aria-pressed") === "true",
  log_level: Number(byId("log_level").value),
}));
saveSettings("language-form", () => ({ language: byId("language-choice").value }));

/* ---- time zone: a city of the device's list, or a POSIX string ---- */

const cityName = city => pageLanguage === "ru" ? city.ru : city.name;

/* The cities by the names the page shows, then "Custom". */
byId("tz-city").replaceChildren(
  ...[...CITIES].sort((a, b) => cityName(a).localeCompare(cityName(b), pageLanguage))
    .map(city => make("option", { value: city.name, textContent: cityName(city) })),
  make("option", { value: "", textContent: "Custom" }));

const cityCalled = name => CITIES.find(city => city.name === name);

/* The browser's zone: its city by the zone's name or by its rules, or the rules alone. */
function detectedZone() {
  const named = Intl.DateTimeFormat().resolvedOptions().timeZone;
  const city = CITIES.find(have => have.iana.includes(named));
  if (city) return { tz: city.zone, city: city.name };
  const tz = posixZone();
  return { tz, city: "" };
}

/* A zone shown: its city when chosen by one or when a city has it, else as written. */
function showZone({ tz, city }) {
  const chosen = cityCalled(city);
  const found = chosen && chosen.zone === tz ? chosen : CITIES.find(have => have.zone === tz);
  byId("tz-city").value = found ? found.name : "";
  byId("tz").value = tz;
  byId("tz-own").hidden = Boolean(found);
}

/* What the form says: the zone and the city it was chosen by, none for a custom zone. */
function chosenZone() {
  const city = cityCalled(byId("tz-city").value);
  return city ? { tz: city.zone, tz_city: city.name } : { tz: byId("tz").value, tz_city: "" };
}

byId("tz-city").addEventListener("change", () => {
  const city = cityCalled(byId("tz-city").value);
  if (city) byId("tz").value = city.zone;
  byId("tz-own").hidden = Boolean(city);
});
byId("tz-detect").addEventListener("click", () => showZone(detectedZone()));

/* ---- the clock by hand: while the network's time is not taken ---- */

/* The browser's wall time, as a date-time field reads it. */
function localNow() {
  const now = new Date();
  return new Date(now.getTime() - now.getTimezoneOffset() * 60000).toISOString().slice(0, 16);
}

/* The date and time are always shown. From the network they belong to the device and cannot
 * be typed. Typed, they are this computer's wall time, and the moment goes to the device. */
function drawClock() {
  byId("clock-value").disabled = isNetworkTime();
  const now = localNow();
  if ((!clockTyped || isNetworkTime()) && byId("clock-value").value !== now) byId("clock-value").value = now;
}

byId("time_auto").addEventListener("click", () => {
  byId("time_auto").setAttribute("aria-pressed", String(!isNetworkTime()));
  byId("clock-value").value = localNow();
  clockTyped = false;
  drawClock();
});

byId("clock-value").addEventListener("input", () => { clockTyped = true; });
setInterval(drawClock, 1000);

/* ---- network: where the device is, and another to join ---- */

function drawNetworkNow() {
  const network = statusFacts().find(([name]) => name === "Network");
  if (stateOf("status") !== "ready") sayState(byId("network-now"), stateOf("status"), loadStatus);
  else byId("network-now").replaceChildren(...factList(network ? network[1] : []));
}

function chooseWifiNetwork() {
  const option = byId("wifi-networks").selectedOptions[0];
  const manual = option?.value === "manual";
  byId("wifi-manual").hidden = !manual;
  byId("ssid").required = manual;
  if (option?.dataset.ssid !== undefined) byId("ssid").value = option.dataset.ssid;
}

function showWifiNetworks(networks, selected = byId("ssid").value) {
  const select = byId("wifi-networks");
  /* A name being typed stays: networks found meanwhile do not replace it. */
  const typing = select.value === "manual";
  const names = [...new Set(networks.map(network => network.ssid).filter(Boolean))];
  if (selected && !typing && !names.includes(selected)) names.unshift(selected);
  const options = names.map((ssid, index) => {
    const option = make("option", { value: String(index), textContent: ssid, translate: false });
    option.dataset.ssid = ssid;
    return option;
  });
  select.replaceChildren(make("option", { value: "", textContent: t("Choose a network") }),
                         ...options, make("option", { value: "manual", textContent: t("Enter network name") }));
  select.value = typing ? "manual" : selected ? String(names.indexOf(selected)) : "";
  if (!typing) chooseWifiNetwork();
}

byId("wifi-networks").addEventListener("change", chooseWifiNetwork);
byId("scan-networks").addEventListener("click", event => deviceAction(() => busy(event.target, async () => {
  const result = await ask("/api/wifi/scan", post({}));
  showWifiNetworks(result.networks);
  if (!result.networks.length) toast("No networks found.");
})));

byId("wifi").addEventListener("submit", async event => {
  event.preventDefault();
  const network = { ssid: byId("ssid").value, password: byId("password").value };
  /* Setting up the device is one step: it learns where it is along with the network. */
  if (settings.tz === ZONE_NOT_SET) {
    const zone = detectedZone();
    network.tz = zone.tz;
    network.tz_city = zone.city;
  }
  if (await send(event.submitter, "/api/wifi", post(network))) afterRestart();
});

/* The networks are scanned when the Network pane opens, once per opening; the button scans
 * again. */
let scanAsked = false;

function wantScan() {
  const open = currentSection() === "settings" && byId("network").classList.contains("current");
  if (!open) {
    scanAsked = false;
    return;
  }
  /* Not before the settings are read: reading them redraws the list. */
  if (scanAsked || stateOf("status") !== "ready" || stateOf("settings") !== "ready") return;
  scanAsked = true;
  byId("scan-networks").click();
}

sectionShown.push(wantScan);

/* ---- letters beyond ASCII: glyph packs ----
 * The device's fonts are ASCII; an alphabet is a pack the user adds. The official catalog
 * lists them, the browser fetches one and hands it to the device. Without a pack its
 * letters are spelled in Latin ones. Asked for when Language is opened, not at every start:
 * the packs belong to that pane alone. */
let glyphsAsked = false;

function wantGlyphs(retryFailed = false, reads) {
  const retry = retryFailed === true;
  if ((glyphsAsked && !(retry && (glyphsReading || stateOf("glyphs") === "failed"))) ||
      stateOf("status") === "loading" || currentSection() !== "settings" ||
      !byId("language").classList.contains("current")) return;
  glyphsAsked = true;
  const loading = loadGlyphs(reads);
  if (retry) return loading;
  loading.catch(() => {});
}

sectionShown.push(wantGlyphs);

/* Opening Language, Refresh and wake share any glyph read already in flight. */
let glyphsReading = null, glyphReads = null;

function loadGlyphs(reads) {
  if (glyphReads?.cancelled) glyphsReading = null;
  if (!glyphsReading) {
    const current = glyphReads = reads || readCycle(false);
    glyphsReading = readGlyphs(current).finally(() => {
      if (glyphReads === current) glyphsReading = glyphReads = null;
    });
  }
  /* Wake also bounds a refresh started by opening Language or pressing Refresh. */
  if (reads) glyphReads.bound();
  return glyphsReading;
}

async function readGlyphs(reads) {
  const rows = byId("glyph-rows");
  let have, offers;
  /* the packs on offer are the official catalog's, on the internet */
  if (isOffline()) {
    glyphsAsked = false; /* asked again once the device is back on its network */
    return sayState(rows, "offline");
  }
  try {
    [have, offers] = await reading("glyphs", async () => {
      if (stateOf("sources") !== "ready") await reads.read("sources", options => loadSources(false, options));
      const url = sources[0] + "/glyphs/index.json";
      const index = await reads.read("glyph-index:" + url, async () => {
        const request = reads.request();
        try {
          const response = await fetch(url, { signal: request.signal });
          request.signal.throwIfAborted();
          if (!response.ok) throw new Error("HTTP " + response.status);
          const json = await response.json();
          request.signal.throwIfAborted();
          return json;
        } catch (error) {
          request.signal.throwIfAborted();
          throw error;
        } finally {
          request.finish();
        }
      });
      return [await reads.read("glyph-packs", options => ask("/api/glyphs", options)), index];
    });
  } catch (error) {
    /* Kept rows stay ready, but a failed refresh still needs another attempt. */
    if (!reads.cancelled) glyphsAsked = false;
    if (stateOf("glyphs") === "failed") sayState(rows, "failed", loadGlyphs);
    throw error;
  }
  if (!offers.length) return sayState(rows, "empty");
  rows.replaceChildren(...offers.map(offer => {
    const row = make("div", { className: "offer" }), text = make("div");
    const isThere = have.packs.some(pack => pack.name === offer.name);
    text.append(make("b", { textContent: offer.title }),
                make("small", { textContent: offer.languages.split(", ").map(language => t(language)).join(", ") }));
    const button = make("button", { textContent: isThere ? "Remove" : "Install" });
    if (isThere) button.className = "quiet";
    const packURL = sources[0] + "/glyphs/" + offer.file;
    button.addEventListener("click", () => deviceAction(() => busy(button, async () => {
      if (isThere) {
        await ask("/api/glyphs/remove?name=" + offer.name, { method: "POST" });
      } else {
        const pack = await (await fetch(packURL)).arrayBuffer();
        await askForApp("/api/glyphs", { method: "POST", body: pack });
      }
      await loadGlyphs();
    })));
    row.append(text, button);
    return row;
  }));
}
