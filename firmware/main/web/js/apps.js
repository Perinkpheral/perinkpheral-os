/* SPDX-License-Identifier: MIT
 * Applications: what the device has, their settings and descriptions; the catalogs' contents;
 * the catalogs themselves. */
"use strict";

let installed = [], sources = [], offered = [], removed = [];

/* Photon: an OpenStreetMap search made for typing, in any language of the name. */
const PLACES_URL = "https://photon.komoot.io/api/?limit=8&lang=en&layer=city&q=";
const PLACES_OFFERED = 6;
const PLACE_TYPING_PAUSE_MS = 250;

/* The device keeps ASCII: "Sao Paulo" for the service's "São Paulo". A name that is not
   Latin letters under its accents has no such form. */
function ascii(text) {
  const apart = text.normalize("NFD");
  // eslint-disable-next-line no-misleading-character-class -- the combining marks are the point
  return /^[ -~\u0300-\u036f]*$/.test(apart) ? apart.replace(/[^ -~]/g, "") : "";
}

/* A place is typed by name and chosen from the results; the choice fills the two hidden
   numbers its setting names. A name typed and not chosen is not a place: the form says so
   when it is saved. */
function placeField(input, latitude, longitude) {
  const list = make("ul"), box = make("div", { className: "place" });
  let found = [], current = -1, pause = 0, asked = 0;
  input.dataset.chosen = input.value;
  const offer = places => {
    found = places;
    current = -1;
    list.replaceChildren(...places.map((place, index) => {
      const row = make("li", { textContent: place.label, translate: false });
      row.addEventListener("mousedown", event => { event.preventDefault(); choose(index); });
      return row;
    }));
  };
  const choose = index => {
    input.value = input.dataset.chosen = found[index].name;
    input.setSelectionRange(0, 0);
    input.scrollLeft = 0;
    latitude.value = found[index].latitude;
    longitude.value = found[index].longitude;
    offer([]);
  };
  const point = index => {
    current = (index + found.length) % found.length;
    [...list.children].forEach((row, at) => row.classList.toggle("current", at === current));
  };
  input.addEventListener("input", () => {
    clearTimeout(pause);
    const name = input.value.trim(), question = ++asked;
    if (!name) {
      input.dataset.chosen = latitude.value = longitude.value = "";
      return offer([]);
    }
    pause = setTimeout(async () => {
      try {
        const answer = await (await fetch(PLACES_URL + encodeURIComponent(name))).json();
        if (question !== asked) return;
        /* A place is offered by its name; a name the results repeat gets its country, as the
         * search names it, and one still repeated its coordinates. The value stored is the name
         * alone. */
        const places = (answer.features || []).map(({ properties: place, geometry: { coordinates: [x, y] } }) => ({
          name: ascii(place.name || "").slice(0, input.maxLength), country: place.country || "", /* shown, not stored */
          longitude: x.toFixed(4), latitude: y.toFixed(4), at: `${y.toFixed(2)}, ${x.toFixed(2)}` }))
          .filter(place => place.name)
          /* One row for what reads the same: the name, the country and the coordinates shown. */
          .filter((place, index, all) => all.findIndex(other => other.name === place.name
            && other.country === place.country && other.at === place.at) === index)
          .slice(0, PLACES_OFFERED);
        const repeated = (place, same) => places.some(other => other !== place && same(other));
        offer(places.map(place => {
          let label = place.name;
          if (repeated(place, other => other.name === place.name)) {
            if (place.country) label += ", " + place.country;
            if (repeated(place, other => other.name === place.name && other.country === place.country))
              {label += ` (${place.at})`;}
          }
          return { ...place, label };
        }));
      } catch (error) {
        offer([]);
      }
    }, PLACE_TYPING_PAUSE_MS);
  });
  input.addEventListener("keydown", event => {
    if (!found.length) return;
    if (event.key === "ArrowDown" || event.key === "ArrowUp") {
      event.preventDefault();
      point(current + (event.key === "ArrowDown" ? 1 : -1));
    } else if (event.key === "Enter") {
      event.preventDefault();
      choose(current < 0 ? 0 : current);
    } else if (event.key === "Escape") {
      event.stopPropagation();
      event.preventDefault();
      offer([]);
    }
  });
  input.addEventListener("blur", () => offer([]));
  box.append(input, list);
  return box;
}

/* What a setting reads as: the stored value (an empty one too), or with nothing stored its
 * default; the device omits such a setting. A list's default is its items, one per line. */
function settingValue(app, key) {
  if (Object.prototype.hasOwnProperty.call(app.values, key)) return app.values[key];
  const setting = app.settings.find(have => have.key === key);
  const preset = setting && setting.default;
  return Array.isArray(preset) ? preset.join("\n") : preset;
}

/* The fields of an application's settings, as its manifest describes them. */
function settingFields(app) {
  const filled = new Set(app.settings.filter(setting => setting.type === "place")
    .flatMap(place => [place.latitude, place.longitude]));
  const hidden = {}, parts = [];
  for (const setting of app.settings) {
    if (!filled.has(setting.key) || setting.unavailable) continue;
    hidden[setting.key] = make("input", { type: "hidden", value: settingValue(app, setting.key) ?? "" });
    hidden[setting.key].dataset.key = setting.key;
    hidden[setting.key].dataset.type = setting.type;
    parts.push(hidden[setting.key]);
  }
  for (const setting of app.settings) {
    /* "hidden": set by something else (an integration, a companion page), not typed here. */
    if (filled.has(setting.key) || setting.hidden) continue;
    const unavailable = setting.unavailable || (setting.type === "place" &&
      app.settings.some(part => [setting.latitude, setting.longitude].includes(part.key) && part.unavailable));
    const field = settingField(app, unavailable ? { ...setting, unavailable: true } : setting);
    if (setting.type === "place" && !unavailable)
      {field[1] = placeField(field[1], hidden[setting.latitude], hidden[setting.longitude]);}
    parts.push(...field);
  }
  return parts;
}

/* A list setting: one item per line, stored as the items joined by line breaks. */

function listField(value) {
  const box = editableList(make("div", { className: "rows" }),
                           { values: value ? value.split("\n") : [], input: { maxLength: MANIFEST_LIST_ITEM_MAX } });
  box.setValue = text => box.setValues(text ? text.split("\n") : []);
  box.listValue = () => box.values().join("\n");
  return box;
}

/* One field of an application's settings, as its manifest describes it. */
function settingField(app, setting) {
  const preset = Array.isArray(setting.default) ? setting.default.join("\n") : setting.default;
  const id = "setting-" + setting.key;
  const value = settingValue(app, setting.key) ?? "";
  const label = make("label", { htmlFor: id, textContent: setting.title });
  if (setting.unavailable) {
    return [label, make("input", { id, disabled: true, placeholder: "Unavailable" })];
  }
  let input;
  if (setting.type === "list") {
    input = listField(value);
  } else if (setting.type === "choice") {
    input = make("select");
    /* An option is what is stored; its label, when the device gives one, is what is shown. With
     * no translation an option is its own label: "celsius" reads "Celsius". */
    const labels = setting.labels || [];
    const labelOf = (option, at) => labels[at] || option.charAt(0).toUpperCase() + option.slice(1);
    input.append(make("option", { value: "", textContent: "-" }));
    setting.options.forEach((option, at) =>
      input.append(make("option", { value: option, textContent: labelOf(option, at) })));
    input.value = value;
  } else {
    input = make("input", { maxLength: MANIFEST_SETTING_VALUE_MAX, autocomplete: "off" });
    if (setting.type === "toggle") {
      input.type = "checkbox";
      input.checked = value === "1";
      label.className = "check";
      label.prepend(input);
    } else if (setting.type === "secret" || setting.type === "link") {
      /* The device does not return a secret: an empty field keeps the stored one. A link (a
       * calendar's address) is a secret too, though typed in the open. */
      input.type = setting.type === "secret" ? "password" : "url";
      input.placeholder = value ? "Unchanged" : setting.type === "link" ? "https://" : "Not set";
      if (setting.type === "link" && preset) {
        /* Defaults are public, custom addresses remain write-only. */
        if (typeof value === "string") input.value = value;
        input.dataset.changed = typeof value === "string" ? "1" : "0";
        input.addEventListener("input", () => { input.dataset.changed = "1"; });
      }
    } else {
      input.inputMode = setting.type === "number" ? "decimal" : "text";
      if (setting.type === "url" || setting.type === "link") {
        /* A server of the user's own with no path, or a whole address. */
        input.type = "url";
        input.placeholder = "https://";
      }
      if (setting.type === "link") input.maxLength = MANIFEST_SETTING_VALUE_MAX;
      input.value = value;
    }
  }
  input.id = id;
  input.dataset.key = setting.key;
  input.dataset.type = setting.type;
  const parts = setting.type === "toggle" ? [label] : [label, input];
  if (setting.type === "link" && preset) {
    const clear = make("button", { type: "button", textContent: "Remove" });
    clear.addEventListener("click", () => {
      input.value = "";
      input.dataset.changed = "1";
      input.placeholder = "Not set";
    });
    parts.push(clear);
  }
  /* The help line stays under its field, filled in or not. */
  if (setting.help) {
    parts.push(make("small", { id: id + "-hint", className: "hint", textContent: setting.help }));
    input.setAttribute("aria-describedby", id + "-hint");
  }
  return parts;
}

let appInDialog = null, appDialogGeneration = 0;

function openAppSettings(app) {
  appDialogGeneration++;
  appInDialog = app;
  show("app-dialog-title", app.title);
  byId("app-fields").replaceChildren(...settingFields(app));
  byId("app-companion").hidden = !app.companion;
  byId("app-dialog").showModal();
  /* Dialog autofocus otherwise scrolls a long place name to its end. */
  for (const input of byId("app-fields").querySelectorAll(".place input")) {
    input.setSelectionRange(0, 0);
    input.scrollLeft = 0;
  }
}

/* ---- the companion ----
 * A page of the application's author that does what a form cannot, such as signing the user in
 * somewhere or choosing from what is there. It opens in its own window and talks to this page
 * in messages:
 *   it says   { perinkpheral: "ready" }
 *   we answer { perinkpheral: "app", name, title, settings, values }  (no secrets)
 *   it says   { perinkpheral: "settings", values: { key: "value" } }
 * and the values go into the form for the user to save. Only the window this page opened is
 * listened to, and only from the companion's address. */
let companion = null;

byId("app-companion").addEventListener("click", () => {
  let url;
  try {
    url = new URL(appInDialog.companion);
    if (url.protocol !== "https:" || !url.hostname || url.username || url.password) throw new Error();
  } catch (_) {
    companion = null;
    toast("Invalid companion address.", "error");
    return;
  }
  companion = { app: appInDialog, origin: url.origin,
                page: window.open(url.href, "perinkpheral-companion", "popup,width=520,height=720") };
  if (!companion.page) toast("Allow pop-ups for this page.", "error");
});

function fillFromCompanion(values) {
  let filled = 0;
  for (const input of byId("app-fields").querySelectorAll("[data-key]")) {
    const value = values[input.dataset.key];
    if (typeof value !== "string" || value.length > MANIFEST_SETTING_VALUE_MAX) continue;
    if (input.dataset.type === "toggle") input.checked = value === "1";
    else if (input.dataset.type === "list") input.setValue(value);
    else input.value = value;
    if (input.dataset.type === "place") input.dataset.chosen = value;
    filled++;
  }
  toast(filled ? "Filled in. Save to apply." : "Nothing to fill in.", filled ? "" : "error");
}

window.addEventListener("message", event => {
  const said = event.data;
  if (!companion || event.source !== companion.page || event.origin !== companion.origin ||
      !said || companion.app !== appInDialog || !byId("app-dialog").open) return;
  if (said.perinkpheral === "ready") {
    const app = companion.app, values = {};
    for (const setting of app.settings)
      {if (setting.type !== "secret" && setting.type !== "link")
        {values[setting.key] = settingValue(app, setting.key) ?? "";}}
    companion.page.postMessage({ perinkpheral: "app", name: app.name, title: app.title,
                                 settings: app.settings, values }, companion.origin);
  } else if (said.perinkpheral === "settings" && said.values && typeof said.values === "object") {
    fillFromCompanion(said.values);
    companion.page.close();
  }
});

/* One page sends one install at a time. Pending clicks are kept only in memory: leaving the
 * page drops them, and an uncertain POST is never replayed. */
const appInstallQueue = [], pendingAppInstalls = new Map();
let appInstallRunning = false, appInstallClosed = false;

function restoreInstallButton(job) {
  if (!job.button) return;
  job.button.textContent = job.label;
  job.button.disabled = false;
}

function install(button, offer, notifyQueued = true) {
  if (!isCurrentOffer(offer) || appInstallClosed) return Promise.resolve(false);
  const name = offer.app.name;
  if (pendingAppInstalls.has(name)) return pendingAppInstalls.get(name).promise;
  const have = installed.find(app => app.name === name);
  if (have && !appUpdateAvailable(have.version, offer.app.version)) return Promise.resolve(false);
  const problem = compatibilityProblem(offer.app);
  if (problem) { toast(problem); return Promise.resolve(false); }
  const job = { button, offer, label: button && button.textContent };
  job.promise = new Promise(resolve => { job.resolve = resolve; });
  pendingAppInstalls.set(name, job);
  appInstallQueue.push(job);
  if (button) button.disabled = true;
  if (appInstallRunning) {
    if (button) button.textContent = t("Queued");
    if (notifyQueued) toast(t("{0} queued.", offerSays(offer, "title")), "passive");
    drawTiles();
  }
  void runAppInstalls();
  return job.promise;
}

async function runAppInstalls() {
  if (appInstallRunning || appInstallClosed) return;
  appInstallRunning = true;
  try {
    // eslint-disable-next-line no-unmodified-loop-condition -- the pagehide handler sets it during the awaits
    while (appInstallQueue.length && !appInstallClosed) {
      const job = appInstallQueue.shift();
      restoreInstallButton(job);
      let done = false;
      try {
        done = await deviceAction(() => {
          job.started = true;
          drawTiles();
          return performInstall(job.button, job.offer);
        }, cancelQueuedInstalls);
      } catch (error) {
        if (!appInstallClosed && !error.deviceAsleep)
          {toast(offerSays(job.offer, "title") + ": " + (translated(error.message) || error.message), "error");}
      } finally {
        pendingAppInstalls.delete(job.offer.app.name);
        if (!appInstallClosed) drawTiles();
        job.resolve(done);
      }
    }
  } finally {
    appInstallRunning = false;
  }
}

window.addEventListener("beforeunload", event => {
  if (!pendingAppInstalls.size) return;
  event.preventDefault();
  event.returnValue = "";
});
window.addEventListener("pagehide", () => {
  appInstallClosed = true;
  cancelQueuedInstalls();
});

function cancelQueuedInstalls() {
  for (const job of appInstallQueue.splice(0)) {
    restoreInstallButton(job);
    pendingAppInstalls.delete(job.offer.app.name);
    job.resolve(false);
  }
}

window.addEventListener("pageshow", event => {
  if (!event.persisted) return;
  appInstallClosed = false;
  void loadApps().catch(error => { if (!error.deviceAsleep) toast(error.message, "error"); });
});

function markPendingInstall(button, offer) {
  const job = pendingAppInstalls.get(offer.app.name);
  if (!job) return;
  button.disabled = true;
  button.textContent = t(job.started ? (installed.some(app => app.name === offer.app.name) ? "Updating" : "Installing") : "Queued");
}

/* Rechecks a queued offer before it starts: another completed action may already have
 * installed it. Permission dialogs also run one at a time. */
async function performInstall(button, offer) {
  if (!isCurrentOffer(offer)) return false;
  const have = installed.find(app => app.name === offer.app.name);
  if (have && !appUpdateAvailable(have.version, offer.app.version)) return false;
  const problem = compatibilityProblem(offer.app);
  if (problem) { toast(problem); return false; }
  if (offer.app.system &&
      !await confirmed(t("{0} requests system access.", offerSays(offer, "title")), "Install")) return false;
  const trusts = offer.app.trusts || [];
  if (trusts.length &&
      !await confirmed(t(trusts.length > 1 ? "{0} trusts its own certificate authorities: {1}."
                                           : "{0} trusts its own certificate authority: {1}.",
                         offerSays(offer, "title"), trusts.join(", ")), "Install")) return false;
  if (appInstallClosed || !isCurrentOffer(offer)) return false;
  const url = "/api/apps/install?source=" + offer.source + "&app=" + encodeURIComponent(offer.app.name);
  const work = async () => {
    const dismiss = toast(t(have ? "Updating {0}…" : "Installing {0}…", offerSays(offer, "title")), "busy passive", true);
    try {
      await askForApp(url, post({ files: offer.app.files, version: offer.app.version,
                                  approved_authorities: trusts.length }));
      if (!appInstallClosed)
        {toast(have ? t("{0} updated to {1}.", offerSays(offer, "title"), offer.app.version) : "Installed.");}
    } catch (error) {
      if (error.deviceAsleep) throw error;
      throw new Error(offerSays(offer, "title") + ": " +
        (error.message === "Failed to fetch" ? t("Device unreachable.") : translated(error.message) || error.message));
    } finally {
      dismiss();
    }
  };
  let done;
  if (button) done = await busy(button, work);
  else {
    try { await work(); done = true; }
    catch (error) { if (!appInstallClosed && !error.deviceAsleep) toast(error.message, "error"); done = false; }
  }
  if (done && !appInstallClosed) await loadApps();
  return done;
}

/* An icon is eleven rows of eleven cells; anything else a catalog gives is no icon. */
const isIcon = icon => Array.isArray(icon) && icon.length === 11 &&
  icon.every(row => typeof row === "string" && row.length === 11);

function picture(icon, cell) {
  const box = make("div", { className: "picture" + (isIcon(icon) ? "" : " none") });
  box.style.width = box.style.height = 11 * cell + "px";
  if (isIcon(icon)) box.append(pixels(icon, cell));
  return box;
}

/* One result for Install, Update and Update all; downloaded manifests are checked again by
 * the device. Missing ABI information is incompatible. */
function compatibilityProblem(app) {
  const result = appCompatibility(app, status);
  if (result === "abi") return t("Update the app.");
  if (result === "firmware") return t("needs firmware {0}", app.firmware);
  return "";
}

/* An application on the device. `offer` is what a catalog has under its name, if any. */
function tile(have, offer) {
  const box = make("div", { className: "tile" });
  box.append(picture(isIcon(have.icon) ? have.icon : offer && offer.app.icon, 5),
             make("b", { textContent: have.title, translate: false }), make("small", { textContent: have.version }));
  /* What the device shows by itself is marked: after a restart, and when the menu is left. */
  if (settings.default_app === have.name) box.append(make("span", { className: "mark", textContent: "Default" }));
  box.append(make("div", { className: "spring" }));
  const tools = make("div", { className: "tools" });
  if (have.settings.some(setting => !setting.hidden))
    {tools.append(iconButton(GEAR, "Settings", () => openAppSettings(have)));}
  tools.append(iconButton(INFO, "Info", () => openAppInfo(have)));
  box.append(tools);
  if (offer && catalogsRead && appUpdateAvailable(have.version, offer.app.version)) {
    /* An update this firmware is too old for is not offered: the tile states what it needs. */
    const needed = compatibilityProblem(offer.app);
    if (needed) {
      box.append(make("small", { className: "needs", textContent: needed }));
    } else {
      const update = make("button", { className: "action", textContent: "Update" });
      update.title = offer.app.version;
      markPendingInstall(update, offer);
      update.addEventListener("click", () => install(update, offer));
      box.append(update);
    }
  }
  const remove = make("button", { className: "action quiet", textContent: "Remove" });
  remove.addEventListener("click", async () => {
    if (await confirmed(t("Remove {0}? Settings are kept while there is space.", have.title), "Remove") &&
        await send(remove, "/api/apps/remove?app=" + encodeURIComponent(have.name), { method: "POST" }))
      {await loadApps();}
  });
  box.append(remove);
  return box;
}

/* ---- what an application is, as its manifest says ---- */

const pace = seconds => seconds % 3600 === 0 ? t("{0} h", seconds / 3600)
                      : seconds % 60 === 0 ? t("{0} min", seconds / 60) : t("{0} s", seconds);

/* A poll's pace: seconds, or "{{key}}" of a setting where the user chose it. */
function paceOf(app, every) {
  const key = typeof every === "string" ? (every.match(/^\{\{(.+)\}\}$/) || [])[1] : null;
  if (!key) return pace(every);
  const setting = app.settings.find(have => have.key === key);
  /* An empty pace is no choice: the device takes the default. */
  const chosen = app.values[key] || (setting && setting.default) || "";
  const at = setting && setting.options ? setting.options.indexOf(chosen) : -1;
  return at >= 0 && setting.labels ? setting.labels[at] : chosen || "-";
}

/* The host of an address; "{{server}}" is wherever the user put the server. */
function hostOf(app, address) {
  const key = (address.match(/^\{\{(\w+)\}\}/) || [])[1];
  /* A host made of a setting inside the address (an item of the user's list) is whatever the
   * user wrote there: shown as "Set by the user", not as the manifest template. */
  if (!key && /^(?:\w+:\/\/)?[^/]*\{\{\w+\}\}/.test(address)) return t("Set by the user");
  /* An address the device keeps to itself (a calendar's) is named, not shown. */
  const value = key ? settingValue(app, key) : "";
  if (key && typeof value !== "string") {
    const kept = app.settings.find(have => have.key === key);
    return (kept ? kept.title : key) + (value ? "" : " (" + t("not set") + ")");
  }
  const whole = key ? address.replace("{{" + key + "}}", value) : address;
  /* A listed port is shown even when it is 80 or 443: with it the entry allows a TCP exchange. */
  if (!key && !whole.includes("://") && /:\d+$/.test(whole)) return whole;
  /* A TCP destination is shown as one, whole: it is any service of that port, not a web server.
   * Not through URL, which older browsers give no host for a scheme of this kind. */
  if (/^tcp:\/\/[^/?#@\s]+:\d+$/i.test(whole)) return whole;
  try {
    return new URL(whole.includes("://") ? whole : "http://" + whole).host;
  } catch (error) {
    const setting = app.settings.find(have => have.key === key);
    return setting ? setting.title + " (" + t("not set") + ")" : address;
  }
}

/* A fact marked true is the application's own data (a name, a host): shown as is, never
 * translated into the page's language. */
function appFacts(app) {
  const hosts = [...new Set([...(app.hosts || []), ...(app.polls || []).map(poll => poll.url).filter(Boolean)]
                            .map(address => hostOf(app, address)))];
  const updates = (app.polls || []).map(poll => poll.manual ? t("On request") : t("Every {0}", paceOf(app, poll.every)));
  return [
    ["Name", app.name, true],
    ["Version", app.version || "-", true],
    hosts.length ? ["Connects to", hosts.join("\n"), true] : ["Connects to", "Nothing"],
    ["Updates", [...new Set(updates)].join(", ") || "On request"],
    ["Starts with device", (app.intents || []).includes("started") ? "Yes" : "No"],
    ["System access", app.system ? "Yes" : "No"],
    ["Writes files", app.writes_files ? "Yes, 32 KB" : "No"],
    (app.trusts || []).length ? ["Own certificate authorities", app.trusts.join(", "), true] : ["Own certificate authorities", "None"],
    ["Screen", app.fullscreen ? "Full" : "With header"],
    ...(app.companion ? [["Set up page", new URL(app.companion).host, true]] : []),
  ];
}

const appDescription = text => pageLanguage === "ru" && /[А-Яа-яЁё]/.test(text)
  ? text.replace(/"([^"\n]+)"/g, "«$1»") : text;

function openAppInfo(app) {
  show("info-dialog-title", app.title);
  show("info-description", appDescription(app.description || ""));
  byId("info-description").hidden = !app.description;
  byId("info-facts").replaceChildren(...appFacts(app).flatMap(([name, value, verbatim]) =>
    [make("dt", { textContent: name }), make("dd", verbatim ? { textContent: value, translate: false } : { textContent: value })]));
  byId("info-dialog").showModal();
}

/* ---- tiles and adding one ---- */

/* What a catalog says of an application (title, description) in the page's language when
 * the application provides it, else in English. */
const offerSays = (offer, what) =>
  ((offer.app.translations || {})[pageLanguage] || {})[what] || offer.app[what] || "";

/* Whether the sources were read: until then the catalog says it is loading and nothing is
 * installed or updated from it. */
let catalogsRead = false;

/* What the catalogs have and the device does not. */
const available = () => offered.filter(offer => !installed.some(have => have.name === offer.app.name));

/* What the catalogs have another version of, that this firmware can run. */
const updates = () => !catalogsRead ? [] : offered.filter(offer => !compatibilityProblem(offer.app) &&
  installed.some(have => have.name === offer.app.name && appUpdateAvailable(have.version, offer.app.version)));

/* The catalog: everything the sources have, the installed among it, as Installed, or Update
 * when the source has another version. Not-installed come first, those installed before and
 * removed first among them (they return with their settings); installed last. */
function drawCatalog() {
  const kept = offer => removed.includes(offer.app.name);
  const isInstalled = offer => installed.some(have => have.name === offer.app.name);
  const isFull = installed.length >= CATALOG_INSTALLED_MAX;
  const wanted = byId("catalog-search").value.trim().toLowerCase();
  const offers = offered;
  const found = offers.filter(offer => !wanted ||
    [offerSays(offer, "title"), offerSays(offer, "description"), offer.app.name].join(" ").toLowerCase().includes(wanted));
  const rows = found.sort((a, b) => isInstalled(a) - isInstalled(b) || kept(b) - kept(a) ||
                                    offerSays(a, "title").localeCompare(offerSays(b, "title"), pageLanguage))
    .map(offer => {
      const row = make("div", { className: "offer" }), text = make("div");
      const needed = compatibilityProblem(offer.app);
      /* Already in the page's language from the index: nothing to translate. */
      text.append(make("b", { textContent: offerSays(offer, "title"), translate: false }));
      if (offerSays(offer, "description"))
        {text.append(make("span", { className: "about", textContent: appDescription(offerSays(offer, "description")), translate: false }));}
      if (offer.app.author)
        {text.append(make("small", { textContent: offer.app.author, translate: false }));}
      text.append(make("small", { textContent: offer.app.version + (kept(offer) ? " - " + t("settings kept") : "") +
                                                (needed ? " - " + needed : "") }));
      const have = installed.find(app => app.name === offer.app.name);
      const isUpdate = have && appUpdateAvailable(have.version, offer.app.version);
      const button = make("button", { className: "quiet", textContent: !have ? "Install" : isUpdate ? "Update" : "Installed" });
      button.disabled = !catalogsRead || Boolean(needed) || (have ? !isUpdate : isFull);
      markPendingInstall(button, offer);
      if (!have || isUpdate) button.addEventListener("click", () => install(button, offer));
      row.append(picture(offer.app.icon, 3), text, button);
      return row;
    });
  const view = byId("catalog-rows");
  /* Until the sources answer the catalog says so, over whatever it has to show meanwhile. */
  const state = stateOf("catalog") === "failed" ? "failed"
    : catalogsRead ? (offers.length ? "" : "empty") : stateOf("catalog");
  const failedSource = state === "failed" && (offers.length || catalogsRead) ? catalogFailedSource : "";
  let note = state ? sameNote(view, state) : null;
  if (note && (note.dataset.source || "") !== failedSource) note = null;
  if (!note && failedSource) {
    note = make("p", { className: "note state", textContent: t("Source unavailable: {0}", failedSource) });
    note.dataset.state = state;
    note.dataset.source = failedSource;
    const refresh = make("button", { type: "button", className: "quiet", textContent: "Refresh" });
    refresh.addEventListener("click", () => busy(refresh, loadCatalogs));
    note.append(refresh);
  }
  note = note || (state ? stateNote(state, loadCatalogs)
    : rows.length ? null : make("p", { className: "note", textContent: "Nothing found." }));
  view.replaceChildren(...(note ? [note] : []), ...rows);
}

byId("catalog-search").addEventListener("input", drawCatalog);
byId("clear-catalog-search").addEventListener("click", () => { byId("catalog-search").value = ""; drawCatalog(); });

/* Tiles follow the device's menu order, as the user set it on the device; one it does not
 * name yet (installed since) goes first. */
function inMenuOrder(apps) {
  const order = settings.menu_order || [];
  const place = app => order.indexOf(app.name);
  return apps.map((app, at) => ({ app, at })).sort((a, b) => place(a.app) - place(b.app) || a.at - b.at)
    .map(({ app }) => app);
}

/* ---- sorting the installed applications ----
 * The pictogram by the heading takes the tiles: they are dragged, and a second press
 * sends the order to the device, which keeps it as the menu's. The tiles themselves
 * do not change while they are dragged. */
const SORT_ICON = ["...........", "..#.....#..", ".###....#..", "..#.....#..", "..#.....#..",
                   "..#.....#..", "..#.....#..", "..#.....#..", "..#....###.", "..#.....#..", "..........."];
/* A session object invalidates pending reads and writes when loadApps() clears sorting. */
let sorting = false;
/* The drag under way, if any. A rebuild of the tiles ends it: drawTiles() calls it
 * before the tiles change under it. */
let dragStop = null;

/* Where a dragged tile lands: it takes the place of the names standing before the gap,
   among the others. */
function orderAfterDrop(order, name, before) {
  const moved = order.find(have => have.name === name);
  if (!moved) {
    return order;
  }
  const rest = order.filter(have => have.name !== name);
  const at = before === null || before === undefined ? rest.length
         : rest.findIndex(have => have.name === before);
  rest.splice(at < 0 ? rest.length : at, 0, moved);
  return rest;
}

function wireTileDrag(box, have) {
  let drag = null;
  /* Ends the drag: a release drops the tile at the gap, a cancel leaves the order as
   * it was. drawTiles() calls stop through dragStop when the tiles change under it. */
  const stop = apply => {
    if (!drag) return;
    /* The tile after the gap is what the dragged tile lands before; the other tiles stand as installed lists them. */
    const drops = drag.started && apply;
    let next = null;
    if (drops) {
      next = drag.gap.nextElementSibling;
      while (next === box) next = next.nextElementSibling;
    }
    if (drag.gap) drag.gap.remove();
    box.classList.remove("dragging");
    box.style.width = box.style.height = box.style.left = box.style.top = "";
    document.body.classList.remove("dragging");
    drag = null;
    dragStop = null;
    if (!drops) return;
    const sibs = Array.from(byId("tiles").children).filter(node => node !== box);
    const rest = installed.filter(entry => entry.name !== have.name);
    const at = next ? sibs.indexOf(next) : -1;
    installed = orderAfterDrop(installed, have.name, at >= 0 && rest[at] ? rest[at].name : null);
    drawTiles();
  };
  box.addEventListener("pointerdown", event => {
    if (!sorting || sorting.saving || drag || event.button !== 0 || event.target.closest("button")) return;
    drag = { x: event.clientX, y: event.clientY, started: false };
    dragStop = () => stop(false);
    box.setPointerCapture(event.pointerId);
  });
  box.addEventListener("pointermove", event => {
    if (!drag) return;
    if (!drag.started) {
      if (Math.hypot(event.clientX - drag.x, event.clientY - drag.y) < 6) return;
      drag.started = true;
      const size = box.getBoundingClientRect();
      drag.offX = drag.x - size.left;
      drag.offY = drag.y - size.top;
      drag.gap = make("div", { className: "gap" });
      drag.gap.style.width = size.width + "px";
      drag.gap.style.height = size.height + "px";
      box.before(drag.gap);
      box.classList.add("dragging");
      box.style.width = size.width + "px";
      box.style.height = size.height + "px";
      document.body.classList.add("dragging");
    }
    box.style.left = event.clientX - drag.offX + "px";
    box.style.top = event.clientY - drag.offY + "px";
    let best = null, nearest = Infinity;
    for (const other of byId("tiles").children) {
      if (other === box || other === drag.gap) continue;
      const rect = other.getBoundingClientRect();
      const distance = (event.clientX - rect.left - rect.width / 2) ** 2 +
                       (event.clientY - rect.top - rect.height / 2) ** 2;
      if (distance < nearest) { nearest = distance; best = other; }
    }
    if (best) {
      const rect = best.getBoundingClientRect();
      const before = event.clientY < rect.top + rect.height / 4 ||
        (Math.abs(event.clientY - rect.top - rect.height / 2) <= rect.height / 4 &&
         event.clientX < rect.left + rect.width / 2);
      if (before) best.before(drag.gap); else best.after(drag.gap);
    }
  });
  box.addEventListener("pointerup", () => stop(true));
  box.addEventListener("pointercancel", () => stop(false));
}

async function startSorting() {
  if (sorting) return;
  const previous = { installed, menuOrder: settings.menu_order };
  const session = { saving: false, submitted: false };
  sorting = session;
  byId("sort-apps").disabled = false;
  /* The device lists applications by title; the drag starts from the menu's order. */
  installed = inMenuOrder(installed);
  const draft = installed;
  drawTiles();
  try {
    const [freshSettings, freshApps] = await Promise.all([
      loadSettings(undefined, false, true),
      loadApps(false, undefined, true),
    ]);
    if (sorting !== session || session.submitted) return;
    settings.menu_order = freshSettings.menu_order;
    if (installed === draft && !dragStop) {
      installed = inMenuOrder(freshApps);
      drawTiles();
    }
  } catch (error) {
    if (sorting !== session || session.submitted) return;
    if (!error.deviceAsleep) toast(translated(error.message) || error.message, "error");
    if (installed !== draft || dragStop) return;
    sorting = false;
    installed = previous.installed;
    settings.menu_order = previous.menuOrder;
    drawTiles();
  }
}

async function applyOrder() {
  if (!sorting || sorting.saving) return;
  const session = sorting === true ? { saving: false, submitted: false } : sorting;
  if (sorting === true) sorting = session;
  const button = byId("sort-apps");
  const previous = { installed, menuOrder: settings.menu_order };
  const draft = installed, order = installed.map(have => have.name);
  session.submitted = true;
  session.saving = true;
  button.disabled = true;
  settings.menu_order = order;
  drawTiles();
  try {
    await ask("/api/apps/order", post({ order }));
    if (sorting !== session) return;
    sorting = false;
    toast("Saved.");
  } catch (error) {
    if (sorting !== session) {
      if (!sorting) settings.menu_order = previous.menuOrder;
      return;
    }
    if (!error.deviceAsleep) toast(translated(error.message) || error.message, "error");
    if (installed !== draft) {
      sorting = false;
      settings.menu_order = previous.menuOrder;
      return;
    }
    if (error.status === 503 || error.deviceAsleep) {
      settings.menu_order = previous.menuOrder;
      session.saving = false;
    } else {
      sorting = false;
      session.saving = false;
      installed = previous.installed;
      settings.menu_order = previous.menuOrder;
      drawTiles();
      /* The order is not the device's to take: read what it holds anew. */
      await loadApps(false).catch(() => {});
    }
  } finally {
    if (!sorting || sorting === session) {
      session.saving = false;
      button.disabled = false;
      drawTiles();
    }
  }
}

byId("sort-apps").append(pixels(SORT_ICON, 2));
byId("sort-apps").addEventListener("click", () => {
  if (sorting && !sorting.saving) void applyOrder();
  else if (!sorting) void startSorting();
});

function drawTiles() {
  /* A rebuild takes the tiles, the dragged one among them, out from under a drag under
   * way: the drag ends as a cancel does before the tiles change. */
  if (dragStop) {
    dragStop();
  }
  byId("auto-update-apps").setAttribute("aria-pressed", String(Boolean(settings.app_auto_update)));
  /* While sorting, the tiles stand as they were dragged; otherwise as the device holds them. */
  const drafting = Boolean(sorting) && !sorting.saving;
  const list = drafting ? installed : inMenuOrder(installed);
  const tiles = list.map(have => tile(have, offered.find(offer => offer.app.name === have.name)));
  if (drafting) list.forEach((have, at) => wireTileDrag(tiles[at], have));
  byId("sort-apps").setAttribute("aria-pressed", String(drafting));
  byId("tiles").classList.toggle("sorting", drafting);
  if (stateOf("apps") !== "ready") sayState(byId("tiles"), stateOf("apps"), loadApps);
  else if (!tiles.length) sayState(byId("tiles"), "empty");
  else byId("tiles").replaceChildren(...tiles);
  const capacity = byId("app-capacity");
  capacity.setAttribute("aria-valuemax", String(CATALOG_INSTALLED_MAX));
  capacity.setAttribute("aria-valuenow", String(installed.length));
  capacity.setAttribute("aria-valuetext", t("{0} of {1}", installed.length, CATALOG_INSTALLED_MAX));
  capacity.firstElementChild.style.width = Math.min(100, installed.length / CATALOG_INSTALLED_MAX * 100) + "%";
  byId("update-all").hidden = updates().length < 2;
  drawCatalog();
}

/* Bulk and individual updates share the queue, including duplicate clicks. */
byId("update-all").addEventListener("click", async () => {
  const button = byId("update-all"), label = button.textContent;
  if (button.disabled) return;
  button.disabled = true;
  button.classList.add("busy");
  button.textContent = t("Updating");
  try {
    await Promise.all(updates().map(offer => install(null, offer, false)));
  } finally {
    button.textContent = label;
    button.classList.remove("busy");
    button.disabled = false;
  }
});

byId("auto-update-apps").addEventListener("click", async () => {
  const button = byId("auto-update-apps");
  const enabled = !settings.app_auto_update;
  if (await send(button, "/api/settings", post({ app_auto_update: enabled }))) {
    settings.app_auto_update = enabled;
    button.setAttribute("aria-pressed", String(Boolean(enabled)));
  }
});

/* Tiles are drawn as soon as the device reports what it holds. What was removed and left its
 * settings belongs to the catalog and is asked afterwards (the device takes half a second).
 * `andRemoved`: false at start, where the catalog's reading asks when done. */
async function loadApps(andRemoved = true, options, preserveSorting = false) {
  /* A fresh list ends the sort session unless the caller is refreshing its draft. */
  if (!preserveSorting) sorting = false;
  let next;
  try {
    next = await reading("apps", () => ask("/api/apps", options));
    if (!preserveSorting) installed = next;
  } finally {
    if (!preserveSorting) drawTiles();
  }
  if (preserveSorting) return next;
  drawDefaultApp();
  openInside(wantedInside);
  if (andRemoved) loadRemoved().catch(() => {});
  return next;
}

async function loadRemoved(options) {
  removed = await ask("/api/apps/removed", options);
  drawCatalog();
}

/* The sources list, as the device keeps it: available without a network too. */
async function loadSources(redraw = true, options) {
  try {
    sources = (await reading("sources", () => ask("/api/sources", options))).sources;
  } catch (error) {
    if (redraw && stateOf("sources") === "failed") sayState(byId("source-rows"), "failed", loadSources);
    throw error;
  }
  if (!redraw && byId("source-rows").values) return;
  editableList(byId("source-rows"), { values: sources, most: CATALOG_SOURCES_MAX, fixedFirst: true, wraps: true,
                                      input: { placeholder: "https://" } });
}

function catalogAuthorIsAllowed(author, source) {
  if (author === undefined) return true;  // Legacy packages predate author metadata.
  return typeof author === "string" && author.length > 0 &&
    new TextEncoder().encode(author).length <= MANIFEST_AUTHOR_MAX && !/[\x00-\x1f\x7f]/.test(author) /* eslint-disable-line no-control-regex -- control characters are what it rejects */ &&
    !author.startsWith(" ") && !author.endsWith(" ") &&
    (author.toLowerCase() !== "perinkpheral" || source === 0);
}

/* ---- the catalog as last read ----
 * Shown at once when the page opens and replaced when the sources answer; until then it says
 * it is loading and nothing is installed from it. Kept in the browser without file lists. */
const CATALOG_KEPT = "perinkpheral-catalog", CATALOG_KEPT_MAX = 200000;
const pageStore = () => { try { return localStorage; } catch (error) { return null; } };

function keepCatalog(store, from, offers) {
  try {
    const text = JSON.stringify({ sources: from, offers: offers.map(
      ({ app, source }) => ({ source, app: { ...app, files: undefined } })) });
    if (text.length > CATALOG_KEPT_MAX) store.removeItem(CATALOG_KEPT);
    else store.setItem(CATALOG_KEPT, text);
  } catch (error) { /* no storage, or no space in it: the catalog loads without the cache */ }
}

/* A catalog application the page can draw: a name, a version and text-valued fields. A
 * source is an untrusted file; one entry with a non-string title must not break the page. */
const isText = value => value === undefined || value === null || typeof value === "string";
function isDrawable(app) {
  return Boolean(app) && typeof app.name === "string" && typeof app.version === "string" &&
    isText(app.title) && isText(app.description) && isText(app.author) && isText(app.firmware) &&
    (app.translations === undefined || app.translations === null ||
      (typeof app.translations === "object" && Object.values(app.translations).every(words =>
        words && typeof words === "object" && isText(words.title) && isText(words.description))));
}

/* The kept catalog, when this page wrote it: sources, and offers the page can draw. */
function keptCatalog(store) {
  try {
    const kept = JSON.parse(store.getItem(CATALOG_KEPT));
    const isValid = Array.isArray(kept.sources) && kept.sources.every(source => typeof source === "string") &&
      Array.isArray(kept.offers) && kept.offers.every(offer => Number.isInteger(offer.source) &&
        isDrawable(offer.app) && !offer.app.files);
    return isValid ? kept : null;
  } catch (error) {
    return null;
  }
}

/* Offers belong to the source list that was read, including its indices. */
let offeredSources = null, catalogReads = null;
let catalogGeneration = 0, sourcesSaving = false;
let catalogFailedSource = "";

function isCurrentOffer(offer) {
  return !sourcesSaving && catalogsRead && offer.generation === catalogGeneration;
}

function invalidateCatalogs(reloadSources = true) {
  for (const reads of new Set([wakeReload, catalogReads])) {
    if (!reads) continue;
    reads.forget("catalog:");
    if (reloadSources) reads.forget("sources");
  }
  catalogGeneration++;
  catalogsRead = false;
  catalogFailedSource = "";
  loadState.catalog = "loading";
  forgetKeptCatalog();
  cancelQueuedInstalls();
  drawTiles();
}

function forgetKeptCatalog() {
  try { pageStore().removeItem(CATALOG_KEPT); } catch (error) { /* no store */ }
  offered = [];
  offeredSources = null;
}

function showKeptCatalog() {
  const kept = keptCatalog(pageStore());
  if (!kept || catalogsRead) return;
  offered = kept.offers;
  offeredSources = kept.sources;
}

/* One catalog load at a time for every caller: page start, Refresh, saved sources. */
let catalogsReading = null;

function loadCatalogs(redrawSources = true, reads = wakeReload || readCycle(false)) {
  if (catalogReads?.cancelled) catalogsReading = null;
  if (!catalogsReading) {
    catalogReads = reads;
    catalogsReading = readCatalogs(redrawSources, reads).finally(() => {
      if (catalogReads === reads) catalogsReading = catalogReads = null;
    });
  }
  return catalogsReading;
}

async function readCatalogs(redrawSources, reads) {
  if (sourcesSaving) return false;
  const started = catalogGeneration;
  const found = [], silent = [];
  try {
    await reads.read("sources", options => loadSources(redrawSources, options));
  } catch (error) {
    if (error.superseded || started !== catalogGeneration || sourcesSaving) return false;
    catalogFailedSource = ""; /* the device did not answer: no source is to blame */
    if (!catalogsRead) loadState.catalog = "failed";
    drawTiles();
    throw error;
  }
  if (started !== catalogGeneration || sourcesSaving) return false;
  if (offeredSources && JSON.stringify(offeredSources) !== JSON.stringify(sources)) invalidateCatalogs(false);
  const generation = catalogGeneration, from = sources.slice();
  for (let source = 0; source < from.length; source++) {
    try {
      const catalog = await reads.read("catalog:" + source + ":" + from[source], async options => {
        const answer = await askForApp("/api/catalog?source=" + source, options);
        if (!answer.apps.every(app => catalogAuthorIsAllowed(app.author, source)))
          {throw new Error("Invalid app author.");}
        return answer;
      });
      if (generation !== catalogGeneration || sourcesSaving) return false;
      /* The first catalog that has an application is its source. */
      for (const app of catalog.apps)
        {if (isDrawable(app) && !found.some(offer => offer.app.name === app.name)) found.push({ app, source, generation });}
    } catch (error) {
      if (error.superseded || generation !== catalogGeneration || sourcesSaving) return false;
      silent.push({ source: from[source], index: source, error });
      /* A later source may reuse a name owned by the unavailable source. */
      break;
    }
  }
  if (silent.length) {
    catalogGeneration++;
    cancelQueuedInstalls();
    found.forEach(offer => { offer.generation = catalogGeneration; });
  }
  /* Sources before the first failure have established precedence for their names. */
  catalogsRead = !silent.length || silent[0].index > 0;
  if (catalogsRead) {
    offered = found;
    offeredSources = from;
  }
  catalogFailedSource = silent.length ? silent[0].source : "";
  loadState.catalog = silent.length ? "failed" : "ready";
  drawTiles();
  /* Kept only once drawn: what cannot be drawn must not return on the next visit. */
  if (!silent.length && loadState.catalog === "ready" && offered === found) keepCatalog(pageStore(), from, found);
  for (const { source, error } of silent)
    {if (!error.deviceAsleep) toast(error.status === 503 ? error.message : t("Source unavailable: {0}", source), "error");}
  reads.read("removed", loadRemoved).catch(() => {});
  return !silent.length;
}

/* ---- sources ---- */

/* A repository link as people paste it, read as the catalog folder in it. */
function catalogAddress(line) {
  const repository = line.trim().replace(/\/+$/, "").replace(/\.git$/, "");
  let match = repository.match(/^https:\/\/github\.com\/([^/]+)\/([^/]+)$/);
  if (match) return "https://raw.githubusercontent.com/" + match[1] + "/" + match[2] + "/HEAD/catalog";
  match = repository.match(/^https:\/\/gitlab\.com\/(.+)$/);
  if (match && !repository.includes("/-/")) return repository + "/-/raw/HEAD/catalog";
  match = repository.match(/^https:\/\/codeberg\.org\/[^/]+\/[^/]+$/);
  if (match) return repository + "/raw/branch/main/catalog";
  return repository;
}

byId("open-sources").replaceWith(iconButton(GEAR, "Sources", () => byId("sources-dialog").showModal()));
/* The sources read again: their current content, without reloading the page. */
const refreshCatalog = iconButton(REFRESH, "Refresh", async () => {
  refreshCatalog.disabled = true;
  try { await loadCatalogs(); } finally { refreshCatalog.disabled = false; }
});
byId("refresh-catalog").replaceWith(refreshCatalog);

byId("sources").addEventListener("submit", async event => {
  event.preventDefault();
  const rows = byId("source-rows");
  if (!rows.values) return; /* the sources were never read: there is nothing to save */
  const added = rows.values().map(catalogAddress).filter(address => address);
  const save = event.submitter || event.target.querySelector("button:not([type])");
  if (sourcesSaving) return;
  return deviceAction(async () => {
    sourcesSaving = true;
    invalidateCatalogs();
    let saved;
    try {
      saved = await busy(save, async () => {
        /* An install may retry its POST: its source indices are kept until it finishes. */
        const dismiss = pendingAppInstalls.size ? toast("Waiting for app installation.", "busy passive", true) : null;
        try {
          await Promise.all([...pendingAppInstalls.values()].map(job => job.promise));
        } finally {
          if (dismiss) dismiss();
        }
        await ask("/api/sources", post({ sources: added }));
      });
    } finally {
      sourcesSaving = false;
    }
    /* Stored sources are read after a refusal too, but the rows the user can correct are kept. */
    if (catalogsReading) await catalogsReading.catch(() => {});
    await loadCatalogs(saved);
  });
});

byId("refresh-catalogs").addEventListener("click", event => busy(event.target, loadCatalogs));

byId("app-settings").addEventListener("submit", async event => {
  event.preventDefault();
  const save = event.submitter;
  if (save.disabled) return;
  /* A setting may be named anything a manifest allows, "__proto__" too. */
  const values = Object.create(null);
  for (const input of byId("app-fields").querySelectorAll("[data-type=place]")) {
    if (input.value !== input.dataset.chosen) {
      toast("Select a place from the list.", "error");
      return input.focus();
    }
  }
  for (const input of byId("app-fields").querySelectorAll("[data-key]")) {
    if (input.dataset.type === "toggle") values[input.dataset.key] = input.checked ? "1" : "0";
    else if (input.dataset.type === "list") values[input.dataset.key] = input.listValue();
    /* A calendar's address is often given as webcal://, which is https. */
    else if (input.dataset.type === "link") {
      if (input.value.trim() || input.dataset.changed === "1")
        {values[input.dataset.key] = input.value.trim().replace(/^webcals?:\/\//i, "https://");}
    }
    else if (input.dataset.type !== "secret" || input.value) values[input.dataset.key] = input.value;
  }
  /* Once saved, the form closes: its typed values, secrets above all, are not sent again
   * with a later save to a server changed meanwhile. It reopens with values reloaded from
   * the device. */
  const generation = appDialogGeneration;
  const name = appInDialog.name;
  const url = "/api/apps/settings?app=" + encodeURIComponent(name);
  const controls = [...byId("app-fields").querySelectorAll("input, select, textarea, button")]
    .filter(control => !control.disabled);
  controls.forEach(control => { control.disabled = true; });
  try {
    if (await send(save, url, post(values))) {
      /* send() releases its button before the list reloads; edits would be lost on close. */
      save.disabled = true;
      try {
        await loadApps();
      } finally {
        /* A same-app form reopened during the save still has the old values. */
        if (generation === appDialogGeneration || appInDialog.name === name) byId("app-dialog").close();
      }
    }
  } finally {
    controls.forEach(control => { control.disabled = false; });
    save.disabled = false;
  }
});
