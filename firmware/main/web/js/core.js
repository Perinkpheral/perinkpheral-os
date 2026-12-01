/* SPDX-License-Identifier: MIT
 * Shared by every part of the page: device requests, notices, confirmations and sections. */
"use strict";

/* The device's limits (CATALOG_INSTALLED_MAX, CATALOG_SOURCES_MAX, MANIFEST_*) come from
 * its headers when the page is built (page.html). */
const ZONE_NOT_SET = "UTC0";
const byId = id => document.getElementById(id);
const show = (id, text) => { byId(id).textContent = text; };
const make = (tag, properties) => Object.assign(document.createElement(tag), properties || {});

/* ---- icons: the device's own, 11 cells per side ---- */

const GEAR = ["....###....", ".##.###.##.", ".#########.", "..##...##..", "###.....###",
              "###.....###", "###.....###", "..##...##..", ".#########.", ".##.###.##.",
              "....###...."];

/* Two arrows round a circle: refresh. */
const REFRESH = ["...####....", "..#....#.#.", ".#......##.", "#......###.", "#..........", "#.........#",
                 "..........#", ".###......#", ".##......#.", ".#.#....#..", "....####..."];
const INFO = ["...#####...", "..#.....#..", ".#...#...#.", "#.........#", "#....#....#",
              "#....#....#", "#....#....#", "#....#....#", ".#...#...#.", "..#.....#..",
              "...#####..."];


/* An icon as the manifest writes it (rows of '#' and '.'), drawn cell by cell. */
function pixels(rows, cell) {
  const NS = "http://www.w3.org/2000/svg", size = rows.length * cell;
  const svg = document.createElementNS(NS, "svg");
  svg.setAttribute("class", "pixels");
  svg.setAttribute("width", size);
  svg.setAttribute("height", size);
  svg.setAttribute("viewBox", "0 0 " + size + " " + size);
  rows.forEach((row, y) => {
    /* A run of ink in a row is one rectangle. */
    for (const run of row.matchAll(/#+/g)) {
      const rect = document.createElementNS(NS, "rect");
      rect.setAttribute("x", run.index * cell);
      rect.setAttribute("y", y * cell);
      rect.setAttribute("width", run[0].length * cell);
      rect.setAttribute("height", cell);
      svg.append(rect);
    }
  });
  return svg;
}

/* Inline SVG origins snap to CSS pixels before the device-pixel grid is applied. */
function centreIcon(svg) {
  if (!svg.getClientRects().length) return;
  const rect = svg.getBoundingClientRect();
  const left = rect.left + scrollX, top = rect.top + scrollY;
  svg.setAttribute("viewBox", `${Math.round(left) - left} ${Math.round(top) - top} ${rect.width} ${rect.height}`);
}

function iconButton(rows, title, onClick) {
  const button = make("button", { className: "icon", title, type: "button" });
  const svg = pixels(rows, 2);
  button.append(svg);
  requestAnimationFrame(() => centreIcon(svg));
  button.addEventListener("click", onClick);
  return button;
}

/* ---- device requests ---- */

const REACHABILITY_EVERY_MS = 5000, REACHABILITY_TIMEOUT_MS = 2000;
const DEVICE_READ_TIMEOUT_MS = 10000;
let reachabilityTimer = 0, reachabilityRequest = null, deviceResponses = 0;
let asleepShown = false, connectionChanges = 0, restarting = null;
let wakeReload = null, wakeReloading = null;
let pendingAction = null;

/* One record per read in a reload: pending and successful work is shared; only failures
 * are removed for retry. Deadlines belong to HTTP requests, including their bodies and
 * each explicit-refusal retry. Ordinary catalogs acquire deadlines only on wake. */
function readCycle(bounded = true) {
  const reads = new Map(), requests = new Set();
  let cancelled = false;
  const superseded = () => Object.assign(new Error("Read superseded."), { superseded: true });
  return {
    get cancelled() { return cancelled; },
    read(what, work) {
      if (cancelled) return Promise.reject(superseded());
      if (!reads.has(what)) {
        const result = Promise.resolve().then(() => {
          if (cancelled) throw superseded();
          return work({ reads: this });
        }).catch(error => {
          if (reads.get(what) === result) reads.delete(what);
          throw error;
        });
        reads.set(what, result);
      }
      return reads.get(what);
    },
    forget(prefix) { for (const key of reads.keys()) if (key.startsWith(prefix)) reads.delete(key); },
    request() {
      if (cancelled) throw superseded();
      const controller = new AbortController();
      let timeout = 0;
      const request = {
        signal: controller.signal,
        bound() { if (!timeout) timeout = setTimeout(() => controller.abort(), DEVICE_READ_TIMEOUT_MS); },
        finish() { clearTimeout(timeout); requests.delete(request); },
        cancel() { controller.abort(superseded()); request.finish(); },
      };
      requests.add(request);
      if (bounded) request.bound();
      return request;
    },
    bound() { bounded = true; requests.forEach(request => request.bound()); },
    cancel() { cancelled = true; requests.forEach(request => request.cancel()); },
  };
}

/* A connection change replaces wake work, including responses that arrive afterwards. */
function cancelWakeReload() {
  if (wakeReload) wakeReload.cancel();
  if (typeof catalogReads !== "undefined" && catalogReads) catalogReads.cancel();
  if (typeof glyphReads !== "undefined" && glyphReads) glyphReads.cancel();
  wakeReload = wakeReloading = null;
}

/* Only saved settings count. Auto can sleep unless the last status reports a USB host;
 * an older status without that field cannot rule out sleep. Checks still run with a USB
 * host so its disconnection can be observed. No setting is inferred from a failed request. */
const maySaveBattery = () => typeof settings !== "undefined" && [1, 2].includes(settings.power_saving);
const savingBattery = () => maySaveBattery() &&
  (settings.power_saving === 1 || typeof status === "undefined" || status.usb_host !== true);
const connectionWaiting = () => connectionChanges > 0 || restarting || byId("updating").open;

function closeAsleep() {
  if (!asleepShown) return;
  asleepShown = false;
  byId("asleep").close();
  if (resumeConfirmation) {
    resumeConfirmation();
    resumeConfirmation = null;
  }
}

function showAsleep() {
  if (document.hidden || connectionWaiting() || !savingBattery()) return false;
  if (!asleepShown) {
    byId("asleep").showModal();
    asleepShown = true;
  }
  return true;
}

/* One transport failure shows the screen; one HTTP response, even a refusal, proves the
 * device is reachable and hides it. Scheduled checks retry only unfinished reads in the
 * same cycle. Failures from requests older than a response are ignored. */
function deviceAnswered(retryWake = false) {
  deviceResponses++;
  if (connectionWaiting()) return;
  if (pendingAction) {
    pendingAction.finish(true);
    closeAsleep();
    return;
  }
  const firstWake = asleepShown && !wakeReload;
  if (asleepShown) {
    closeAsleep();
    if (!wakeReload) wakeReload = startPageReload();
  }
  if (!wakeReload || (!firstWake && !retryWake) || wakeReloading || document.hidden) return;
  const reads = wakeReload;
  const reload = Promise.resolve().then(async () => {
    if (wakeReloading !== reload) return;
    const complete = await loadAll(reads, true);
    if (wakeReload === reads && complete !== false) wakeReload = null;
  }).catch(() => {}).finally(() => {
    if (wakeReloading !== reload) return;
    wakeReloading = null;
    scheduleReachability();
  });
  wakeReloading = reload;
  scheduleReachability();
}

async function deviceFetch(url, options) {
  const observed = deviceResponses;
  options?.signal?.throwIfAborted();
  let response;
  try {
    response = await fetch(url, options);
  } catch (error) {
    options?.signal?.throwIfAborted();
    if ((error.message === "Failed to fetch" || error.name === "TypeError") &&
        observed === deviceResponses && showAsleep()) error.deviceAsleep = true;
    throw error;
  }
  options?.signal?.throwIfAborted();
  deviceAnswered();
  return response;
}

function stopReachability() {
  clearTimeout(reachabilityTimer);
  const request = reachabilityRequest;
  reachabilityRequest = null;
  if (request) request.abort();
}

function scheduleReachability() {
  clearTimeout(reachabilityTimer);
  if (document.hidden || connectionWaiting() || (!maySaveBattery() && !wakeReload) ||
      reachabilityRequest) return;
  reachabilityTimer = setTimeout(checkReachability, REACHABILITY_EVERY_MS);
}

/* A small status read every five seconds, with two seconds to answer and no overlapping
 * checks. Hiding the tab or starting a connection change aborts and discards its check;
 * returning to the tab checks at once. HTTP errors are reachable, not evidence of sleep. */
async function checkReachability() {
  stopReachability();
  if (document.hidden || connectionWaiting() || (!maySaveBattery() && !wakeReload)) return;
  const request = new AbortController(), observed = deviceResponses;
  reachabilityRequest = request;
  const timeout = setTimeout(() => request.abort(), REACHABILITY_TIMEOUT_MS);
  try {
    const response = await fetch("/api/status", { cache: "no-store", signal: request.signal });
    if (request !== reachabilityRequest) return;
    request.signal.throwIfAborted();
    deviceAnswered(true);
    const current = response.ok ? await response.json().catch(() => null) : null;
    if (request === reachabilityRequest && current && typeof current.usb_host === "boolean")
      {status.usb_host = current.usb_host;}
  } catch (error) {
    if (request === reachabilityRequest && observed === deviceResponses) showAsleep();
  } finally {
    clearTimeout(timeout);
    if (request === reachabilityRequest) {
      reachabilityRequest = null;
      scheduleReachability();
    }
  }
}

/* Check before starting any action UI or sending a mutation. The caller keeps its inputs
 * in the closure. A wake runs that closure once instead of reloading over those inputs;
 * leaving the page, section or dialog drops it. Sent requests are never replayed here. */
function deviceAction(work, onCancel = () => {}) {
  if (pendingAction) return Promise.resolve(false);
  if (wakeReload) cancelWakeReload();
  if (!savingBattery()) return work();
  const route = location.hash;
  const dialogs = [...document.querySelectorAll("dialog[open]")].filter(dialog => dialog !== byId("asleep"));
  const closing = [...dialogs, byId("asleep")];
  return new Promise(resolve => {
    const finish = ready => {
      pendingAction = null;
      window.removeEventListener("hashchange", leave);
      window.removeEventListener("pagehide", leave);
      closing.forEach(dialog => dialog.removeEventListener("close", leave));
      resolve(ready);
    };
    const cancel = () => {
      onCancel();
      finish(false);
    };
    const leave = () => {
      cancel();
      stopReachability();
      scheduleReachability();
    };
    pendingAction = { finish, cancel };
    window.addEventListener("hashchange", leave);
    window.addEventListener("pagehide", leave);
    closing.forEach(dialog => dialog.addEventListener("close", leave));
    checkReachability();
  }).then(ready => {
    if (!ready) return false;
    if (location.hash !== route || dialogs.some(dialog => !dialog.open)) {
      onCancel();
      return false;
    }
    return work();
  });
}

/* Restart, network setup and recovery own their waiting UI from the first request,
 * including the button's success pause. They discard any pending sleep check or screen. */
async function changingConnection(work) {
  connectionChanges++;
  stopReachability();
  cancelWakeReload();
  closeAsleep();
  try { return await work(); }
  finally { connectionChanges--; scheduleReachability(); }
}

async function ask(url, options) {
  const request = options?.reads?.request();
  if (request) options = { signal: request.signal };
  try {
    const answer = await deviceFetch(url, options);
    const json = await answer.json();
    options?.signal?.throwIfAborted();
    if (!answer.ok) {
      const error = new Error(json.error || "HTTP " + answer.status);
      error.status = answer.status;
      throw error;
    }
    return json;
  } catch (error) {
    options?.signal?.throwIfAborted();
    throw error;
  } finally {
    request?.finish();
  }
}

/* Catalog reads, app installs and glyph uploads are repeated only after an explicit refusal.
 * A lost response may mean the installation was committed, so it must not be replayed. */
async function askForApp(url, options) {
  const delays = [2000, 4000, 8000];
  let dismiss = null;
  try {
    for (let attempt = 0; ; attempt++) {
      try {
        return await ask(url, options);
      } catch (error) {
        const occupied = error.status === 503 && ["Not enough memory.", "Device busy."].includes(error.message);
        const interrupted = error.status === 502 && error.message === "Download failed.";
        if (!occupied && !interrupted) throw error;
        if (attempt === delays.length) {
          if (occupied) error.message = "Device busy. Try again shortly.";
          throw error;
        }
        if (dismiss) dismiss();
        dismiss = toast(occupied ? "Device busy. Retrying" : "Download interrupted. Retrying", "busy", true);
        await new Promise(resolve => setTimeout(resolve, delays[attempt]));
      }
    }
  } finally {
    if (dismiss) dismiss();
  }
}

const post = body => ({ method: "POST", body: JSON.stringify(body) });

/* ---- notices: on the button that caused them, and in the corner ---- */

/* A message in the corner. It goes by itself unless `stays`; a click dismisses it.
 * Returns the function that dismisses it. */
function toast(text, kind, stays) {
  const box = make("div", { className: "toast" + (kind ? " " + kind : ""), textContent: text });
  const close = () => box.remove();
  box.addEventListener("click", close);
  /* An open dialog covers the page: the message must be inside it to be seen. */
  (document.querySelector("dialog[open]") || document.body).append(byId("toasts"));
  byId("toasts").append(box);
  if (!stays) setTimeout(close, kind === "error" ? 6000 : 3500);
  return close;
}

/* Button labels while the work runs and after it. */
const WORDS = { Save: ["Saving", "Saved"], Install: ["Installing", "Installed"],
                Remove: ["Removing", "Removed"], Update: ["Updating", "Updated"],
                "Update all": ["Updating", "Updated"],
                Connect: ["Connecting", "Connected"], Restart: ["Restarting", "Restarting"],
                "Enter recovery": ["Entering recovery", "Entering recovery"],
                "Factory reset": ["Resetting", "Reset"], Refresh: ["Loading", "Refresh"],
                Set: ["Setting", "Set"], "Check for updates": ["Checking", "Check for updates"],
                Screenshot: ["Saving", "Saved"] };

/* Runs the work with the button showing it: dots while it runs, a tick when done, then the
 * original label a moment later. Failures go to the corner. Returns whether it succeeded. */
async function busy(button, work) {
  const label = button.textContent;
  /* The label may be in the page's language; the words are English and are substituted where they stand. */
  const words = WORDS[Object.keys(WORDS).find(word => label.startsWith(word) || label.startsWith(t(word)))] ||
                [label, label];
  /* The width is kept: the text changes, the layout does not. */
  button.style.minWidth = button.offsetWidth + "px";
  button.disabled = true;
  button.classList.add("busy");
  button.textContent = words[0];
  let done = true;
  try {
    await work();
  } catch (error) {
    if (!error.deviceAsleep)
      {toast(error.message === "Failed to fetch" ? "Device unreachable." : error.message, "error");}
    done = false;
  }
  button.classList.remove("busy");
  if (done && words[1] !== label) {
    button.classList.add("done");
    button.textContent = words[1];
    await new Promise(resolve => setTimeout(resolve, 1400));
    button.classList.remove("done");
  }
  button.textContent = label;
  button.disabled = false;
  return done;
}

/* The device's "Saved." duplicates the button's tick; any other message ("Restart to
 * apply.") goes to the corner. */
const send = (button, url, options) => deviceAction(() => {
  const work = () => busy(button, async () => {
    if (["/api/reset", "/api/wifi"].includes(url)) toast(CONFIRM_ON_DEVICE);
    const answer = await ask(url, options);
    const isPlain = !answer.ok || answer.ok === "Saved." || answer.ok.endsWith("Restarting.");
    if (!isPlain) toast(answer.ok);
  });
  return ["/api/restart", "/api/reset", "/api/wifi"].includes(url) ? changingConnection(work) : work();
});

/* ---- places that wait for the device ----
 * One wording everywhere: "Loading..." until the first answer, "Empty." for an empty answer,
 * "Could not load." with Refresh for no answer. Data read once stays visible while it is
 * read again: only a place with nothing to show says it waits or failed. */
const loadState = {}; /* by what is read - apps, status, settings, catalog, sources, glyphs, log: unset while loading */
const STATE_WORDS = { loading: "Loading...", empty: "Empty.", failed: "Could not load.",
                      offline: "Catalog unavailable." };
const stateOf = what => loadState[what] || "loading";

function stateNote(state, again) {
  const note = make("p", { className: "note state", textContent: t(STATE_WORDS[state]) });
  note.dataset.state = state;
  if (state === "failed" && again) {
    const button = make("button", { type: "button", className: "quiet", textContent: t("Refresh") });
    button.addEventListener("click", () => busy(button, again));
    note.append(button);
  }
  return note;
}

/* The existing note when it already says the same: a Refresh in progress keeps its button. */
const sameNote = (box, state) => [...box.children].find(
  child => child.classList.contains("state") && child.dataset.state === state);

/* The box shows the state and nothing else. */
function sayState(box, state, again) {
  box.replaceChildren(sameNote(box, state) || stateNote(state, again));
}

/* Reads what a place shows and keeps its state: ready with an answer, failed with none ever. */
async function reading(what, read) {
  try {
    const answer = await read();
    loadState[what] = "ready";
    return answer;
  } catch (error) {
    if (loadState[what] !== "ready") loadState[what] = "failed";
    throw error;
  }
}

/* Irreversible actions are confirmed on the device's own screen. */
const CONFIRM_ON_DEVICE = "Confirm on the device.";

/* A question before an irreversible action; `notes`, when given, stand under it as written
 * (what a release brings). */
let confirmationQueue = Promise.resolve(), resumeConfirmation = null;

function confirmed(text, action, notes) {
  /* Each answer belongs to the question visible when the dialog closed. */
  const open = () => {
    /* Queued installs can reach their next question after a transport failure. */
    if (asleepShown) return new Promise(resolve => { resumeConfirmation = resolve; }).then(open);
    show("confirm-text", text);
    show("confirm-yes", action);
    show("confirm-notes", notes || "");
    byId("confirm-notes").hidden = !notes;
    const dialog = byId("confirm-dialog");
    dialog.returnValue = "no";
    return new Promise(resolve => {
      dialog.addEventListener("close", () => resolve(dialog.returnValue === "yes"), { once: true });
      dialog.showModal();
    });
  };
  const answer = confirmationQueue.then(open);
  confirmationQueue = answer.catch(() => {});
  return answer;
}

/* After a restart the device is unreachable for a while; then the page reloads everything.
 * A device that did not respond when the page opened is retried the same way, sooner, with
 * the "Connecting" notice instead of "Restarting". */
function afterRestart(why = "Restarting", wait = 9000, reads = null) {
  if (restarting) return;
  stopReachability();
  cancelWakeReload();
  closeAsleep();
  reads = reads || startPageReload();
  restarting = toast(why, "busy", true);
  setTimeout(async function retry() {
    try {
      await loadAll(reads);
      restarting();
      restarting = null;
      scheduleReachability();
    } catch (error) {
      setTimeout(retry, 2000);
    }
  }, wait);
}

/* ---- sections ----
 * "#settings" is a section, "#settings:language" a tab of it; "#apps:weather" is the section
 * with the settings of an application open, "#apps:weather:info" with its description,
 * "#apps:catalogs" with the list of catalogs. */

const sectionShown = [];  /* what a section does when it comes into view: (name) => void */

function currentSection() {
  const wanted = (location.hash.slice(1) || "apps").split(":")[0];
  /* A section is named by data-section, not an id: an id would be the target of its own
   * address, which the browser scrolls to when the page opens at it. */
  return document.querySelector(`section[data-section="${CSS.escape(wanted)}"]`) ? wanted : "apps";
}

function showSection() {
  const inside = (location.hash.slice(1) || "apps").split(":").slice(1).join(":");
  const name = currentSection();
  if (name === "settings") {
    wantedInside = null;
    showPane(byId(inside) && byId(inside).classList.contains("pane") ? inside : "general");
  } else openInside(name === "apps" ? inside : null);
  for (const section of document.querySelectorAll("section"))
    {section.classList.toggle("current", section.dataset.section === name);}
  for (const link of document.querySelectorAll("nav .links a")) {
    link.classList.toggle("current", link.hash === "#" + name);
    /* On a phone the menu is a scrolling line: the open section is scrolled into view. */
    if (link.hash === "#" + name)
      {document.fonts.ready.then(() => requestAnimationFrame(() => {
        const row = link.parentElement.getBoundingClientRect(), at = link.getBoundingClientRect();
        if (at.right > row.right) link.parentElement.scrollLeft += at.right - row.right;
        else if (at.left < row.left) link.parentElement.scrollLeft -= row.left - at.left;
      }));}
  }
  for (const shown of sectionShown) shown(name);
  /* The browser scrolls to what the link names; a section starts at its top. */
  scrollTo(0, 0);
}

let wantedInside = null;

function openInside(what) {
  const route = location.hash.slice(1) || "apps";
  wantedInside = currentSection() === "apps" && route === "apps:" + what ? what : null;
  if (!wantedInside) return;
  if (wantedInside === "catalogs") {
    byId("sources-dialog").showModal();
    wantedInside = null;
    return;
  }
  /* An application's settings can open once the device has reported what it holds. */
  const [name, page] = wantedInside.split(":");
  const app = installed.find(have => have.name === name);
  if (app && page === "info") {
    openAppInfo(app);
    wantedInside = null;
  } else if (app && app.settings.length) {
    openAppSettings(app);
    wantedInside = null;
  }
}

function showPane(name) {
  for (const pane of document.querySelectorAll(".pane"))
    {pane.classList.toggle("current", pane.id === name);}
  for (const tab of byId("tabs").children) {
    tab.classList.toggle("current", tab.dataset.pane === name);
    /* On a phone the tabs are one scrolling row: the chosen one is scrolled into view once its
     * section is laid out in its own font. */
    if (tab.dataset.pane === name)
      {document.fonts.ready.then(() => requestAnimationFrame(() => {
        const row = tab.parentElement.getBoundingClientRect(), at = tab.getBoundingClientRect();
        if (at.right > row.right) tab.parentElement.scrollLeft += at.right - row.right;
        else if (at.left < row.left) tab.parentElement.scrollLeft -= row.left - at.left;
      }));}
  }
}

for (const tab of byId("tabs").children)
  {tab.addEventListener("click", () => { location.hash = "#settings:" + tab.dataset.pane; });}

for (const close of document.querySelectorAll("[data-close]"))
  {close.addEventListener("click", () => close.closest("dialog").close());}

const centreAllIcons = () => { for (const svg of document.querySelectorAll("button.icon > svg")) centreIcon(svg); };
const iconPositions = new ResizeObserver(centreAllIcons);
/* On a phone the menu above main moves it without resizing it, when it rewraps or its font arrives. */
for (const area of document.querySelectorAll("nav, main, .head, .tiles")) iconPositions.observe(area);
document.fonts.ready.then(centreAllIcons);

/* A dialog taller than the screen scrolls above its buttons, which stay at the bottom edge
 * (style.css); a line over them says there is more below. */
const dialogHeights = new ResizeObserver(sizes => {
  for (const { target } of sizes) {
    const dialog = target.closest("dialog");
    dialog.classList.toggle("tall", dialog.scrollHeight > dialog.clientHeight + 1);
  }
});
for (const dialog of document.querySelectorAll("dialog")) {
  dialogHeights.observe(dialog);
  if (dialog.firstElementChild) dialogHeights.observe(dialog.firstElementChild);
}

/* A field for an address: read whole, wrapped over as many lines as needed, still one line of text. */
function wrappingField(properties) {
  const field = make("textarea", Object.assign({ rows: 1 }, properties));
  const fit = () => {
    field.style.height = "auto";
    field.style.height = field.scrollHeight + 2 + "px";
  };
  field.addEventListener("input", () => {
    if (/\s/.test(field.value)) field.value = field.value.replace(/\s+/g, "");
    fit();
  });
  /* Enter saves the form, as in a one-line field. */
  field.addEventListener("keydown", event => {
    if (event.key !== "Enter") return;
    event.preventDefault();
    /* With its button named: a submit without a submitter has no button to show the work on. */
    if (field.form) field.form.requestSubmit(field.form.querySelector("button:not([type])") || undefined);
  });
  /* The height is known once the field is visible, and changes with its width. */
  new ResizeObserver(fit).observe(field);
  return field;
}

/* A list the user edits one line at a time: a field per item, each with a button that removes
 * it, and one at the end that adds a line until `most` lines exist. A fixed first line (the
 * official catalog) is shown and kept. box.values() returns the others.
 * `wraps`: the items are addresses, shown whole. */
function editableList(box, { values, most = Infinity, fixedFirst = false, wraps = false, input = {} }) {
  const FIELDS = "input, textarea";
  const row = (value, isFixed) => {
    const line = make("div");
    const properties = Object.assign({ value, spellcheck: false, autocomplete: "off" }, input);
    const field = wraps ? wrappingField(properties) : make("input", properties);
    field.disabled = isFixed;
    line.append(field);
    if (!isFixed) {
      const remove = make("button", { type: "button", className: "quiet", textContent: "−",
                                      title: "Remove" });
      remove.addEventListener("click", () => { line.remove(); drawAdd(); });
      line.append(remove);
    }
    return line;
  };
  const drawAdd = () => {
    for (const old of box.querySelectorAll(".add")) old.remove();
    if (box.querySelectorAll(FIELDS).length >= most) return;
    const add = make("button", { type: "button", className: "quiet add", textContent: "+", title: "Add" });
    add.addEventListener("click", () => {
      const line = row("", false);
      add.before(line);
      line.querySelector(FIELDS).focus();
      drawAdd();
    });
    box.append(add);
  };
  box.setValues = list => {
    box.replaceChildren(...list.map((value, index) => row(value, fixedFirst && index === 0)));
    drawAdd();
  };
  box.values = () => [...box.querySelectorAll(FIELDS)].filter(field => !field.disabled).map(field => field.value.trim())
    .filter(value => value);
  box.setValues(values);
  return box;
}
