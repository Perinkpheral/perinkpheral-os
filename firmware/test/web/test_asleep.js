// SPDX-License-Identifier: MIT
// Real requests, reachability checks and waiting flows with a scripted device and clock.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");
const read = name => fs.readFileSync(path.join(__dirname, "../../main/web", name), "utf8");
const core = read("js/core.js"), main = read("js/main.js"), device = read("js/device.js"), apps = read("js/apps.js");
const flush = async () => { for (let step = 0; step < 100; step++) await Promise.resolve(); };

function eventTarget() {
  const handlers = {};
  return {
    listeners: {},
    addEventListener(event, handler, options = {}) {
      (handlers[event] ||= []).push({ handler, once: options.once });
      this.listeners[event] = (...args) => {
        let result;
        for (const entry of [...handlers[event]]) {
          if (entry.once) this.removeEventListener(event, entry.handler);
          result = entry.handler(...args);
        }
        return result;
      };
    },
    removeEventListener(event, handler) {
      handlers[event] = (handlers[event] || []).filter(entry => entry.handler !== handler);
    },
  };
}

function page(power = 1, usb) {
  const elements = new Map(), timers = new Map(), events = {}, requests = [], messages = [], loads = [];
  let nextTimer = 0, reloads = 0, now = 0;
  const byId = id => {
    if (!elements.has(id)) {elements.set(id, {
      ...eventTarget(), id, open: false, style: {}, offsetWidth: 80, textContent: "Save", opens: 0, options: [],
      classList: { add() {}, remove() {} },
      append(option) { this.options.push(option); },
      replaceChildren(...options) { this.options = options; },
      setAttribute() {},
      showModal() { this.open = true; this.opens++; },
      close(value) {
        this.open = false;
        if (value !== undefined) this.returnValue = value;
        Promise.resolve().then(() => this.listeners.close?.());
      },
    });}
    return elements.get(id);
  };
  const context = vm.createContext({
    AbortController, AbortSignal, Uint8Array, DataView, TextDecoder, Blob,
    window: eventTarget(),
    document: { hidden: false, getElementById: byId,
      querySelectorAll: () => [...elements.values()].filter(element => element.open),
      addEventListener(event, handler) { events[event] = handler; } },
    settings: { power_saving: power }, status: { usb_host: usb, wifi: "online" },
    location: { hash: "#apps", reload() {} }, t: text => text,
    setTimeout(callback, delay) { const id = ++nextTimer; timers.set(id, { callback, delay, at: now + delay }); return id; },
    clearTimeout: id => timers.delete(id), setInterval: () => 0, clearInterval() {},
    fetch: async (url, options) => {
      requests.push({ url, options });
      if (context.fetchNext) return context.fetchNext(url, options);
      if (context.unreachable) throw TypeError("Failed to fetch");
      return { ok: true, json: async () => url === "/api/status" ? { usb_host: context.usb, wifi: "online" }
        : url === "/api/settings" ? { power_saving: power } : url === "/api/apps" ? [] : { ok: "Saved." } };
    },
    wantGlyphs() {}, wantScan() {}, currentSection: () => "apps", drawTiles() {},
    catalogsRead: true, loadCatalogs: async () => { loads.push("catalog"); },
  });
  vm.runInContext(core.slice(0, core.indexOf("/* ---- sections ----")), context);
  context.send = vm.runInContext("send", context);
  context.toast = (text, kind) => { messages.push({ text, kind }); return () => {}; };
  for (const [name, url, target] of [["loadStatus", "/api/status", "status"],
    ["loadSettings", "/api/settings", "settings"], ["loadApps", "/api/apps", null]]) {
    context[name] = async (...args) => {
      loads.push(url);
      const answer = await context.ask(url, args[name === "loadApps" ? 1 : 0]);
      if (target) Object.assign(context[target], answer);
    };
  }
  vm.runInContext(main.slice(0, main.indexOf('window.addEventListener("hashchange"')), context);
  const loadAll = context.loadAll;
  context.loadAll = (...args) => { reloads++; return loadAll(...args); };
  vm.runInContext(main.slice(main.indexOf("/* Escape abandons"), main.indexOf("/* Initial connection")), context);
  const tick = async delay => {
    const entry = [...timers].find(([, timer]) => timer.delay === delay);
    assert(entry, "expected a timer for " + delay);
    timers.delete(entry[0]);
    await entry[1].callback();
    await flush();
  };
  return { context, byId, requests, messages, loads, timers, tick,
    async advance(milliseconds) {
      const until = now + milliseconds;
      for (;;) {
        const next = [...timers].filter(([, timer]) => timer.at <= until).sort((a, b) => a[1].at - b[1].at)[0];
        if (!next) break;
        now = next[1].at;
        timers.delete(next[0]);
        void next[1].callback();
        await flush();
      }
      now = until;
      await flush();
    },
    get reloads() { return reloads; },
    get asleep() { return byId("asleep").open; },
    hide(hidden) { context.document.hidden = hidden; events.visibilitychange(); },
  };
}

async function testFailuresAndWake() {
  for (const [power, usb, expected] of [[1, false, true], [1, true, true], [2, false, true],
    [2, undefined, true], [2, true, false], [0, false, false], [undefined, false, false]]) {
    const test = page(power, usb);
    if (power === undefined) test.context.settings = {};
    test.context.unreachable = true;
    assert.equal(await test.context.busy(test.byId("save"), () => test.context.ask("/api/settings")), false);
    assert.equal(test.asleep, expected, `power ${power}, USB ${usb}`);
    assert.equal(test.messages.length, expected ? 0 : 1, "the sleep screen replaces the network-error toast");
    assert.equal(test.requests.length, 1, "a failed request is never replayed");
    assert.equal(test.byId("save").disabled, false);
    if (!expected) continue;
    await assert.rejects(test.context.ask("/api/apps"));
    assert.equal(test.byId("asleep").opens, 1, "another failure keeps the same screen");
    let prevented = false;
    test.byId("asleep").listeners.cancel({ preventDefault() { prevented = true; } });
    assert.equal(prevented, true, "Escape cannot close the screen");
    test.context.unreachable = false;
    await test.context.ask("/api/apps");
    assert.equal(test.asleep, false, "the first answer closes the screen");
    await flush();
    assert.equal(test.reloads, 1, "concurrent answers cause only one state reload");
    assert.deepEqual(test.loads, ["/api/status", "/api/settings", "/api/apps", "catalog"]);
  }
  const http = page();
  http.context.fetchNext = async () => ({ ok: false, status: 503, json: async () => ({ error: "Device busy." }) });
  await http.context.busy(http.byId("save"), () => http.context.ask("/api/settings"));
  assert.equal(http.asleep, false, "an HTTP refusal is not a network failure");
  assert.deepEqual(http.messages, [{ text: "Device busy.", kind: "error" }]);

  const external = page();
  await external.context.busy(external.byId("save"), async () => { throw TypeError("Failed to fetch"); });
  assert.equal(external.asleep, false, "a failed external download does not imply device sleep");
  assert.equal(external.messages.length, 1);
}

async function testReachability() {
  const test = page();
  test.context.unreachable = true;
  test.context.scheduleReachability();
  await test.tick(5000);
  assert.equal(test.asleep, true, "an idle visible page notices the first failure");
  assert.equal(test.requests[0].url, "/api/status");
  assert.equal(test.requests[0].options.cache, "no-store");
  test.context.unreachable = false;
  await test.tick(5000);
  assert.equal(test.asleep, false);
  assert.equal(test.reloads, 1);
  test.hide(true);
  assert.equal(test.timers.size, 0, "hidden tabs have no reachability timer");
  const before = test.requests.length;
  await test.context.checkReachability();
  assert.equal(test.requests.length, before);
  test.hide(false);
  await flush();
  assert.equal(test.requests.length, before + 1, "returning checks at once");

  const off = page(0);
  off.context.scheduleReachability();
  await off.context.checkReachability();
  assert.equal(off.requests.length, 0, "power saving off retains the existing request behaviour");

  const auto = page(2, true);
  auto.context.usb = false;
  await auto.context.checkReachability();
  assert.equal(auto.context.status.usb_host, false, "Auto observes USB disconnection while reachable");
  auto.context.unreachable = true;
  await auto.tick(5000);
  assert.equal(auto.asleep, true);

  for (const hide of [false, true]) {
    const timeout = page();
    timeout.context.fetchNext = (_url, options) => new Promise((resolve, reject) => {
      options.signal.addEventListener("abort", () => reject(options.signal.reason));
    });
    const pending = timeout.context.checkReachability();
    if (hide) timeout.hide(true);
    else await timeout.tick(2000);
    await pending;
    assert.equal(timeout.asleep, !hide, "only a live check's timeout can show the screen");
  }

  const stale = page();
  let fail;
  stale.context.fetchNext = () => new Promise((resolve, reject) => { fail = reject; });
  const pending = stale.context.checkReachability();
  stale.context.fetchNext = null;
  await stale.context.ask("/api/apps");
  fail(TypeError("Failed to fetch"));
  await pending;
  assert.equal(stale.asleep, false, "an older check cannot cover a newer response");
}

async function testWakeReloadRetry() {
  const test = page();
  test.context.unreachable = true;
  await assert.rejects(test.context.ask("/api/settings", { method: "POST" }));
  test.context.unreachable = false;
  let appReads = 0, finishApps;
  test.context.fetchNext = async url => {
    if (url === "/api/apps") {
      appReads++;
      if (appReads < 3) return { ok: false, status: 503, json: async () => ({ error: "Device busy." }) };
      return new Promise(resolve => { finishApps = () => resolve({ ok: true, json: async () => [] }); });
    }
    return { ok: true, json: async () => url === "/api/status" ? { usb_host: false, wifi: "online" }
      : { power_saving: 1 } };
  };
  await test.context.checkReachability();
  await flush();
  assert.equal(test.asleep, false, "a reachable device dismisses the wake instruction despite a refused read");
  assert.equal(test.reloads, 1);
  await test.tick(5000);
  assert.equal(test.reloads, 2, "a later successful probe retries the failed wake reload");
  assert(!test.loads.includes("catalog"), "catalog reload waits for the device reads to succeed");
  await test.tick(5000);
  assert.equal(test.reloads, 3, "the reload remains pending through repeated read refusals");
  await test.context.ask("/api/status");
  await test.context.ask("/api/settings");
  assert.equal(test.reloads, 3, "concurrent answers keep one reload in flight");
  finishApps();
  await flush();
  assert.equal(test.loads.filter(url => url === "catalog").length, 1);
  await test.tick(5000);
  assert.equal(test.reloads, 3, "a completed reload is not repeated by later probes");
  assert.equal(test.requests.filter(request => request.options?.method === "POST").length, 1,
    "wake retries only reads, never the failed mutation");

  const delayed = page();
  delayed.context.unreachable = true;
  await assert.rejects(delayed.context.ask("/api/apps"));
  let finishSettings;
  delayed.context.fetchNext = async url => {
    if (url === "/api/settings") {
      return new Promise(resolve => {
        finishSettings = () => resolve({ ok: true, json: async () => ({ power_saving: 0 }) });
      });
    }
    return { ok: url !== "/api/apps", status: 503, json: async () => ({ error: "Device busy." }) };
  };
  await delayed.context.checkReachability();
  await flush();
  await delayed.context.ask("/api/status");
  assert.equal(delayed.reloads, 1, "a refused read cannot release a reload whose other reads are unfinished");
  assert([...delayed.timers.values()].some(timer => timer.delay === 5000),
    "reachability checks continue during unfinished reload reads");
  await delayed.tick(5000);
  assert.equal(delayed.reloads, 1, "a probe cannot duplicate an unfinished reload");
  finishSettings();
  await flush();
  delayed.context.unreachable = false;
  delayed.context.fetchNext = async url => ({ ok: true, json: async () => url === "/api/settings"
    ? { power_saving: 0 } : {} });
  let catalogReads = 0;
  delayed.context.loadCatalogs = async () => {
    catalogReads++;
    return catalogReads > 1;
  };
  await delayed.tick(5000);
  assert.equal(delayed.reloads, 2, "pending reads are retried even after power saving is disabled");
  assert.equal(catalogReads, 1);
  delayed.hide(true);
  assert.equal(delayed.timers.size, 0, "a pending catalog refresh pauses with a hidden page");
  delayed.hide(false);
  await flush();
  assert.equal(delayed.loads.filter(url => url === "/api/settings").length, 1,
    "a failed catalog read does not repeat successful device reads");
  assert.equal(catalogReads, 2);
  assert.equal(delayed.timers.size, 0, "a complete reload with power saving off stops probing");
}

async function testWakeCatalogFollowup() {
  for (const transportFailure of [false, true]) {
    const test = page(), removedReads = [];
    let unavailable = true;
    Object.assign(test.context, {
      TextEncoder, MANIFEST_AUTHOR_MAX: 63, CATALOG_SOURCES_MAX: 4, sources: [], offered: [],
      drawCatalog() {}, editableList() {}, cancelQueuedInstalls() {},
    });
    vm.runInContext(apps.slice(apps.indexOf("async function loadRemoved("),
      apps.indexOf("/* ---- sources ---- */")), test.context);
    test.context.unreachable = true;
    await assert.rejects(test.context.ask("/api/settings", { method: "POST" }));
    test.context.unreachable = false;
    test.context.fetchNext = async url => {
      if (url === "/api/apps/removed") {
        return new Promise(resolve => removedReads.push(() => resolve({ ok: true, json: async () => [] })));
      }
      if (url.startsWith("/api/catalog") && unavailable) {
        if (transportFailure) throw TypeError("Failed to fetch");
        return { ok: false, status: 502, json: async () => ({ error: "Invalid catalog entry." }) };
      }
      return { ok: true, json: async () => url === "/api/status" ? { usb_host: false, wifi: "online" }
        : url === "/api/settings" ? { power_saving: 1 }
        : url === "/api/sources" ? { sources: ["https://catalog.test"] }
        : url.startsWith("/api/catalog") ? { apps: [] } : [] };
    };
    await test.context.checkReachability();
    await flush();
    assert.equal(test.reloads, 1);
    assert.equal(removedReads.length, 1, "partial catalogs also load retained settings");
    removedReads.shift()();
    await flush();
    assert.equal(test.reloads, 1, "a late follow-up cannot immediately retry the failed wake reload");
    await test.tick(5000);
    assert.equal(test.loads.filter(url => url === "/api/settings").length, 1,
      "catalog failures retry within the same cycle without replacing successful device state");
    assert.equal(test.requests.filter(request => request.url.startsWith("/api/catalog?")).length, 2,
      "the scheduled check retries the failed catalog refresh");
    assert.equal(test.reloads, 2, "repeated failures wait for another scheduled check");
    unavailable = false;
    await test.tick(5000);
    assert.equal(removedReads.length, 0, "catalog retries never repeat a successful follow-up read");
    assert.equal(test.reloads, 3);
    assert.equal(test.requests.filter(request => request.options?.method === "POST").length, 1);
  }
}

async function testWakeCatalogPreservesDrafts() {
  for (const failedSource of [0, 1]) {
    const test = page();
    Object.assign(test.context, {
      TextEncoder, MANIFEST_AUTHOR_MAX: 63, CATALOG_SOURCES_MAX: 4, sources: [], offered: [],
      drawCatalog() {}, editableList() {}, cancelQueuedInstalls() {},
      drawSettingsState() {}, setLanguage() {}, showZone() {}, showWifiNetworks() {},
      drawClock() {}, drawDefaultApp() {}, drawStatus() {},
    });
    test.context.document.createElement = () => ({});
    const settings = read("js/settings.js");
    vm.runInContext(settings.slice(settings.indexOf("async function loadSettings("),
      settings.indexOf("function drawDefaultApp(")), test.context);
    vm.runInContext(apps.slice(apps.indexOf("async function loadRemoved("),
      apps.indexOf("/* ---- sources ---- */")), test.context);
    test.context.unreachable = true;
    await assert.rejects(test.context.ask("/api/settings", { method: "POST" }));
    let catalogUnavailable = true;
    test.context.fetchNext = async url => {
      if (url === "/api/catalog?source=" + failedSource && catalogUnavailable)
        {return { ok: false, status: 502, json: async () => ({ error: "Invalid catalog entry." }) };}
      return { ok: true, json: async () => url === "/api/status" ? { usb_host: false, wifi: "online" }
        : url === "/api/settings" ? { power_saving: 0, device_name: "Saved name", tz: "UTC1" }
        : url === "/api/sources" ? { sources: ["https://first.test", "https://second.test"] }
        : url.startsWith("/api/catalog?") ? { apps: [] } : [] };
    };
    await test.context.checkReachability();
    await flush();
    assert.equal(test.asleep, false);
    assert.equal(test.byId("device_name").value, "Saved name");
    test.byId("device_name").value = "Unsaved name";
    const attempts = () => test.requests.filter(request => request.url === "/api/catalog?source=" + failedSource).length;
    for (let attempt = 2; attempt <= 3; attempt++) {
      await test.tick(5000);
      assert.equal(attempts(), attempt, "an unavailable catalog is retried on later probes");
      assert.equal(test.byId("device_name").value, "Unsaved name",
        "catalog retries must preserve an unsaved Settings draft");
    }
    test.hide(true);
    assert.equal(test.timers.size, 0, "catalog retries pause while hidden, even with power saving now off");
    catalogUnavailable = false;
    test.hide(false);
    await flush();
    assert.equal(attempts(), 4, "returning retries the pending catalog");
    assert.equal(vm.runInContext('stateOf("catalog")', test.context), "ready");
    assert.equal(test.byId("device_name").value, "Unsaved name");
    assert.equal(test.requests.filter(request => request.url === "/api/settings" && !request.options?.method).length, 1);
    assert.equal(test.requests.filter(request => request.url === "/api/apps").length, 1);
    assert.equal(test.requests.filter(request => request.url === "/api/sources").length, 1);
    assert.equal(test.requests.filter(request => request.url === "/api/catalog?source=" + (1 - failedSource)).length, 1,
      "successful sources are never repeated during retries");
    assert.equal(test.requests.filter(request => request.options?.method === "POST").length, 1);
    assert.equal(test.timers.size, 0, "successful catalog recovery finishes the wake refresh");
  }
}

async function testStalledWakeReload() {
  for (const [url, stage] of [["/api/settings", "headers"], ["/api/settings", "body"],
    ["/api/catalog?source=0", "body"]]) {
    const test = page();
    test.context.unreachable = true;
    await assert.rejects(test.context.ask("/api/settings", { method: "POST" }));
    test.context.unreachable = false;
    let stalled = true, signal;
    test.context.fetchNext = async (pathAsked, options) => {
      if (test.context.unreachable) throw TypeError("Failed to fetch");
      if (stalled && pathAsked === url) {
        signal = options?.signal;
        const wait = () => new Promise((resolve, reject) => {
          signal?.addEventListener("abort", () => reject(signal.reason), { once: true });
        });
        return stage === "headers" ? wait() : { ok: true, json: wait };
      }
      return { ok: true, json: async () => pathAsked === "/api/status" ? { usb_host: false, wifi: "online" }
        : pathAsked === "/api/settings" ? { power_saving: 1 } : {} };
    };
    test.context.loadCatalogs = (_redraw, reads) => reads.read("catalog:0", options =>
      test.context.ask("/api/catalog?source=0", options));
    await test.context.checkReachability();
    await flush();
    assert.equal(test.reloads, 1);
    assert([...test.timers.values()].some(timer => timer.delay === 5000),
      "a stalled " + url + " " + stage + " cannot suspend reachability checks");
    assert(signal, "the stalled read receives an abort signal through its body");
    const before = test.requests.length;
    await test.tick(5000);
    assert.equal(test.requests.length, before + 1, "only a status probe runs while the reload is stalled");
    assert.equal(test.reloads, 1);
    test.hide(true);
    test.hide(false);
    await flush();
    assert.equal(test.requests.length, before + 2, "returning to the tab probes during the stalled reload");
    assert.equal(test.reloads, 1);
    test.context.unreachable = true;
    await test.tick(5000);
    assert.equal(test.asleep, true, "a stalled reload cannot suppress sleep detection");
    test.context.unreachable = false;
    await test.tick(5000);
    assert.equal(test.asleep, false, "a probe still detects wake during the stalled reload");
    assert.equal(test.reloads, 1, "wake cannot start a concurrent reload");
    while ([...test.timers.values()].some(timer => timer.delay === 10000)) await test.tick(10000);
    assert.equal(signal.aborted, true, "the deadline aborts stalled " + stage);
    assert.equal(vm.runInContext("wakeReloading", test.context), null, "the timed-out reload finishes");
    stalled = false;
    await test.tick(5000);
    assert.equal(test.reloads, 2, "a later probe retries the unfinished reads after the timeout");
    assert.equal(test.requests.filter(request => request.url === url && !request.options?.method).length, 2,
      "a later scheduled check retries the timed-out read");
    assert.equal(test.requests.filter(request => request.options?.method === "POST").length, 1,
      "timeouts never replay the original mutation");
  }
}

async function testCatalogStartedBeforeSleep() {
  for (const url of ["/api/catalog?source=0", "/api/sources"]) {for (const stage of ["body", "headers"]) {
    const test = page();
    Object.assign(test.context, {
      TextEncoder, MANIFEST_AUTHOR_MAX: 63, CATALOG_SOURCES_MAX: 4, sources: [], offered: [],
      drawCatalog() {}, editableList() {}, cancelQueuedInstalls() {},
    });
    vm.runInContext(apps.slice(apps.indexOf("async function loadRemoved("),
      apps.indexOf("/* ---- sources ---- */")), test.context);
    let stalled = true, signal;
    test.context.fetchNext = async (pathAsked, options) => {
      if (test.context.unreachable) throw TypeError("Failed to fetch");
      if (stalled && pathAsked === url) {
        signal = options?.signal;
        const wait = () => new Promise((resolve, reject) => {
          signal?.addEventListener("abort", () => reject(signal.reason), { once: true });
        });
        return stage === "headers" ? wait() : { ok: true, json: wait };
      }
      return { ok: true, json: async () => pathAsked === "/api/status" ? { usb_host: false, wifi: "online" }
        : pathAsked === "/api/settings" ? { power_saving: 1 }
        : pathAsked === "/api/sources" ? { sources: ["https://catalog.test"] }
        : pathAsked.startsWith("/api/catalog?") ? { apps: [] } : [] };
    };
    const initialCatalog = test.context.loadCatalogs().catch(() => {});
    await flush();
    const initialSignal = signal;
    assert(![...test.timers.values()].some(timer => timer.delay === 10000),
      "a catalog started before sleep has no deadline until the wake reload adopts it");
    test.context.unreachable = true;
    await assert.rejects(test.context.ask("/api/settings", { method: "POST" }));
    assert.equal(test.asleep, true);
    test.context.unreachable = false;
    await test.context.checkReachability();
    await flush();
    assert.equal(test.reloads, 1);
    assert.equal(test.requests.filter(request => request.url === url).length, 1,
      "wake shares the catalog read that started before sleep");
    assert(initialSignal, url + " " + stage + " must be cancellable when adopted by wake");
    while ([...test.timers.values()].some(timer => timer.delay === 10000)) await test.tick(10000);
    await initialCatalog;
    assert.equal(initialSignal.aborted, true, "the deadline covers the pre-sleep " + stage);
    assert.equal(vm.runInContext("wakeReloading", test.context), null, "the pre-sleep read cannot hold the wake reload forever");
    assert.equal(vm.runInContext("catalogsReading", test.context), null, "the stalled catalog releases its shared read");
    stalled = false;
    test.context.unreachable = true;
    await test.tick(5000);
    assert.equal(test.asleep, true);
    test.context.unreachable = false;
    await test.tick(5000);
    assert.equal(test.asleep, false);
    assert.equal(test.reloads, 2, "a later wake cycle can reload device state");
    assert.equal(vm.runInContext('stateOf("catalog")', test.context), "ready");
    assert.equal(test.requests.filter(request => request.url === url).length, 2);
    assert.equal(test.requests.filter(request => request.options?.method === "POST").length, 1,
      "the stalled catalog never replays the failed mutation");
  }}
}

async function testAutoAfterVisibilityGap() {
  for (const hiddenResponse of [false, true]) {
    const test = page(2, true);
    test.hide(true);
    if (hiddenResponse) {
      test.context.usb = true;
      await test.context.loadStatus();
    }
    test.context.unreachable = true;
    const before = test.requests.length;
    test.hide(false);
    await flush();
    assert.equal(test.requests.length, before + 1, "returning probes the device at once");
    assert.equal(test.asleep, true, "Auto cannot trust a USB observation from before the visibility gap");
    await test.tick(5000);
    assert.equal(test.asleep, true, "failed probes keep USB state unknown");
    assert.equal(test.byId("asleep").opens, 1);
    test.context.unreachable = false;
    test.context.usb = true;
    await test.tick(5000);
    assert.equal(test.asleep, false);
    assert.equal(test.reloads, 1);
    assert.equal(test.context.status.usb_host, true, "a new status response restores the USB observation");
    test.context.unreachable = true;
    await test.tick(5000);
    assert.equal(test.asleep, false, "Auto still respects a fresh USB-host observation");
  }
}

async function testQueuedConfirmations() {
  const test = page();
  Object.assign(test.context, {
    installed: [],
    isCurrentOffer: () => true, compatibilityProblem: () => "", appUpdateAvailable: () => true,
    offerSays: offer => offer.app.title,
  });
  vm.runInContext(apps.slice(apps.indexOf("const appInstallQueue"), apps.indexOf("/* An icon is")), test.context);
  let loseInstall;
  test.context.fetchNext = url => url === "/api/status"
    ? Promise.resolve({ ok: true, json: async () => ({}) })
    : new Promise((resolve, reject) => { loseInstall = reject; });
  const first = { source: 0, app: { name: "first", title: "First", version: "1.0.0", files: [] } };
  const second = { source: 0, app: { name: "second", title: "Second", version: "1.0.0", files: [],
    trusts: ["Private CA"] } };
  const failed = test.context.install(null, first), queued = test.context.install(null, second);
  await flush();
  test.context.fetchNext = async () => { throw TypeError("Failed to fetch"); };
  loseInstall(TypeError("Failed to fetch"));
  await flush();
  assert.equal(await failed, false);
  assert.equal(test.asleep, true);
  assert.equal(test.byId("confirm-dialog").open, false,
    "the queued authority approval must not cover the BACK instruction");
  assert.equal(test.requests.filter(request => request.options?.method === "POST").length, 1,
    "queued work waits without replaying the failed installation");
  const following = test.context.confirmed("Another question?", "Remove");
  await flush();
  assert.equal(test.byId("confirm-dialog").opens, 0, "all queued confirmations wait for wake");
  test.context.fetchNext = null;
  await test.context.checkReachability();
  await flush();
  const dialog = test.byId("confirm-dialog");
  assert.equal(test.asleep, false);
  assert.equal(dialog.open, true, "wake resumes the already queued question");
  assert.equal(dialog.opens, 1);
  assert.equal(test.byId("confirm-text").textContent, "Another question?");
  dialog.close("no");
  assert.equal(await following, false);
  await flush();
  assert.equal(dialog.opens, 2);
  assert.match(test.byId("confirm-text").textContent, /trusts its own certificate authority/);
  dialog.close("yes");
  await queued;
  const installs = test.requests.filter(request => request.url.startsWith("/api/apps/install"));
  assert.deepEqual(installs.map(request => request.url.split("app=")[1]), ["first", "second"]);
}

async function testWaitingFlows() {
  for (const why of ["Restarting", "Connecting"]) {
    const test = page();
    test.context.unreachable = true;
    await assert.rejects(test.context.ask("/api/apps"));
    assert.equal(test.asleep, true);
    test.context.afterRestart(why, 9000);
    assert.equal(test.asleep, false, "a waiting flow discards an existing sleep screen");
    const before = test.requests.length;
    await test.context.checkReachability();
    assert.equal(test.requests.length, before);
    await assert.rejects(test.context.ask("/api/apps"));
    assert.equal(test.asleep, false, why + " owns failures");
    assert.equal(test.messages.at(-1).text, why);
    test.context.unreachable = false;
    await test.tick(9000);
    test.context.unreachable = true;
    await test.tick(5000);
    assert.equal(test.asleep, true, "detection resumes after reconnecting");
  }
  for (const url of ["/api/restart", "/api/reset", "/api/wifi"]) {
    const test = page(0);
    test.context.unreachable = true;
    assert.equal(await test.context.send(test.byId("save"), url, { method: "POST" }), false);
    assert.equal(test.asleep, false, "power saving off keeps the transition error UI: " + url);
    assert.equal(test.messages.at(-1).text, "Device unreachable.");
  }
  const initial = page();
  initial.context.loadAll = async () => { throw TypeError("Failed to fetch"); };
  vm.runInContext(main.slice(main.indexOf("/* Initial connection")), initial.context);
  await flush();
  assert.equal(initial.asleep, false);
  assert.equal(initial.messages.at(-1).text, "Connecting");

  const update = page();
  update.context.unreachable = true;
  await assert.rejects(update.context.ask("/api/apps"));
  let finishHeader;
  vm.runInContext(device.slice(device.indexOf("/* ---- firmware ---- */"), device.indexOf('byId("updating-reload")')),
    update.context);
  update.context.unreachable = false;
  const updating = update.context.updateFirmware({ size: 512,
    slice: () => ({ arrayBuffer: () => new Promise(resolve => { finishHeader = resolve; }) }) });
  await flush();
  update.context.unreachable = true;
  assert.equal(update.byId("updating").open, true);
  assert.equal(update.asleep, false, "firmware update removes the sleep screen before opening");
  const before = update.requests.length;
  await update.context.checkReachability();
  assert.equal(update.requests.length, before, "firmware update has no background reachability checks");
  await assert.rejects(update.context.ask("/api/apps"));
  assert.equal(update.asleep, false, "a concurrent page failure cannot cover the update");
  finishHeader(new Uint8Array(304).buffer);
  await updating;
  await assert.rejects(update.context.ask("/api/apps"));
  assert.equal(update.asleep, false, "a stopped update retains its own screen");
}

async function testStoppedUpdater() {
  for (const image of [null, "https://firmware.test/image.bin"]) {
    const test = page(0);
    vm.runInContext(device.slice(device.indexOf("/* ---- firmware ---- */"), device.indexOf('byId("updating-reload")')),
      test.context);
    test.context.unreachable = true;
    await test.context.updateFirmware(image);
    assert.equal(test.byId("updating-title").textContent, "Update stopped");
    assert.equal(test.byId("updating-buttons").hidden, false, "Reload remains available after failure");
    let prevented = false;
    test.byId("updating").listeners.cancel?.({ preventDefault() { prevented = true; } });
    if (!prevented) test.byId("updating").close();
    assert.equal(prevented, true, "Escape stays blocked after an invalid image or failed download until Reload");
    assert.equal(test.byId("updating").open, true);
    await test.context.checkReachability();
    assert.equal(test.asleep, false, "the retained updater owns the waiting UI");
  }
}

function testWording() {
  const html = read("page.html"), i18n = read("js/i18n.js");
  const dialog = html.match(/<dialog id="asleep"[\s\S]*?<\/dialog>/)[0];
  assert.match(dialog, /class="updating asleep"/);
  assert.match(dialog, /class="mark"/);
  assert.doesNotMatch(dialog, /<button|class="timer"/);
  const translations = [
    ["Perinkpheral is saving battery", "Perinkpheral в режиме экономии батареи"],
    ["Press BACK to wake the device", "Нажмите кнопку BACK, чтобы разбудить устройство"],
  ];
  for (const language of ["en", "ru"]) {
    const context = vm.createContext({ localStorage: { getItem: () => language } });
    vm.runInContext(i18n.slice(0, i18n.indexOf("const SAID")), context);
    for (const [english, russian] of translations) {
      assert(dialog.includes(english));
      assert.equal(context.t(english), language === "ru" ? russian : english);
    }
  }
}

function useCatalogReader(test) {
  Object.assign(test.context, {
    TextEncoder, MANIFEST_AUTHOR_MAX: 63, CATALOG_SOURCES_MAX: 4, sources: [], offered: [],
    drawCatalog() {}, editableList() {}, cancelQueuedInstalls() {},
  });
  vm.runInContext(apps.slice(apps.indexOf("async function loadRemoved("),
    apps.indexOf("/* ---- sources ---- */")), test.context);
}

function useStateReaders(test) {
  Object.assign(test.context, {
    installed: [], statusAt: 0, wantedInside: null, openInside() {},
    drawSettingsState() {}, setLanguage() {}, showZone() {}, showWifiNetworks() {},
    drawClock() {}, drawDefaultApp() {}, drawStatus() {},
  });
  test.context.document.createElement = () => ({});
  const settings = read("js/settings.js");
  vm.runInContext(settings.slice(settings.indexOf("async function loadSettings("),
    settings.indexOf("function drawDefaultApp(")), test.context);
  vm.runInContext(device.slice(device.indexOf("async function loadStatus("),
    device.indexOf("function drawStatus(")), test.context);
  vm.runInContext(apps.slice(apps.indexOf("async function loadApps("),
    apps.indexOf("async function loadRemoved(")), test.context);
}

async function testOrdinaryCatalogReads() {
  for (const power of [0, 1, 2]) {for (const url of ["/api/sources", "/api/catalog?source=0"]) {
    for (const stage of ["headers", "body"]) {
      const test = page(power);
      useCatalogReader(test);
      test.context.AbortSignal = { timeout(delay) {
        const request = new AbortController();
        test.context.setTimeout(() => request.abort(), delay);
        return request.signal;
      } };
      let finish, signal, completed = false;
      test.context.fetchNext = async (asked, options) => {
        const body = asked === "/api/sources" ? { sources: ["https://catalog.test"] }
          : asked.startsWith("/api/catalog?") ? { apps: [{ name: "clock", version: "1.0.0" }] } : [];
        if (asked !== url) return { ok: true, json: async () => body };
        signal = options?.signal;
        const wait = () => new Promise((resolve, reject) => {
          signal?.addEventListener("abort", () => reject(signal.reason), { once: true });
          finish = () => resolve(stage === "headers" ? { ok: true, json: async () => body } : body);
        });
        return stage === "headers" ? wait() : { ok: true, json: wait };
      };
      const reading = test.context.loadCatalogs().catch(() => {}).finally(() => { completed = true; });
      await flush();
      // Run every deadline that would expire during a six-minute poll and download wait.
      for (const [id, timer] of [...test.timers]) {
        if (timer.delay > 360000) continue;
        test.timers.delete(id);
        timer.callback();
        await flush();
      }
      assert.equal(Boolean(signal?.aborted), false, `ordinary ${url} ${stage}, saving ${power}, keeps waiting`);
      assert.equal(completed, false, "an ordinary catalog has no wake deadline");
      finish();
      await reading;
      assert.equal(vm.runInContext('stateOf("catalog")', test.context), "ready");
      assert.equal(test.context.offered[0].app.name, "clock");
    }
  }}
}

async function testStartupReadDeadlines() {
  for (const restart of [false, true]) {for (const stalledURL of ["/api/status", "/api/settings", "/api/apps"]) {
    for (const stage of ["headers", "body"]) {
      const test = page();
      useStateReaders(test);
      let signal;
      test.context.fetchNext = async (url, options) => {
        if (url !== stalledURL) return { ok: false, status: 503, json: async () => ({ error: "Device busy." }) };
        signal = options?.signal;
        const wait = () => new Promise((resolve, reject) => {
          signal?.addEventListener("abort", () => reject(signal.reason), { once: true });
        });
        return stage === "headers" ? wait() : { ok: true, json: wait };
      };
      let recovery;
      if (restart) {
        test.context.afterRestart();
        recovery = test.tick(9000);
      } else vm.runInContext(main.slice(main.indexOf("/* Initial connection")), test.context);
      await flush();
      assert(signal, `${restart ? "restart" : "startup"} bounds ${stalledURL} ${stage}`);
      assert.equal(vm.runInContext("connectionChanges", test.context), restart ? 0 : 1);
      await test.tick(10000);
      if (recovery) await recovery;
      await flush();
      assert.equal(signal.aborted, true, "the deadline aborts the stalled request or body");
      assert.equal(vm.runInContext("connectionChanges", test.context), 0, "startup releases the waiting flow");
      assert.equal(test.messages.at(-1).text, restart ? "Restarting" : "Connecting");
      test.context.fetchNext = null;
      await test.tick(2000);
      assert.equal(vm.runInContext("restarting", test.context), null, "recovery can finish after the deadline");
      assert(test.loads.includes("catalog"));
      test.context.unreachable = true;
      await test.tick(5000);
      assert.equal(test.asleep, true, "reachability checks resume after recovery");
    }
  }}
}

async function testRestartConsumesWake() {
  const test = page();
  useStateReaders(test);
  test.context.unreachable = true;
  await assert.rejects(test.context.ask("/api/settings", { method: "POST" }));
  test.context.fetchNext = async url => ({ ok: url !== "/api/apps", status: 503,
    json: async () => url === "/api/apps" ? { error: "Device busy." }
      : url === "/api/status" ? { wifi: "online" } : { power_saving: 1 } });
  await test.context.checkReachability();
  await flush();
  assert.equal(vm.runInContext("Boolean(wakeReload)", test.context), true);
  test.context.unreachable = false;
  test.context.fetchNext = null;
  test.context.afterRestart();
  await test.tick(9000);
  const reads = test.requests.length, reloads = test.reloads;
  test.byId("device_name").value = "Draft after restart";
  await test.tick(5000);
  assert.equal(test.reloads, reloads, "successful restart consumes the failed wake reload");
  assert.equal(test.requests.length, reads + 1, "only the reachability check runs after restart recovery");
  assert.equal(test.byId("device_name").value, "Draft after restart");
  assert.equal(vm.runInContext("Boolean(wakeReload)", test.context), false);

  for (const url of ["/api/settings", "/api/sources", "/api/catalog?source=0"]) {
    for (const stage of ["headers", "body"]) {
      const late = page();
      useStateReaders(late);
      useCatalogReader(late);
      late.context.unreachable = true;
      await assert.rejects(late.context.ask("/api/settings", { method: "POST" }));
      let finish, signal, stall = true;
      late.context.fetchNext = async (asked, options) => {
        const body = asked === "/api/status" ? { wifi: "online", usb_host: false }
          : asked === "/api/settings" ? { power_saving: 1, device_name: "Saved name" }
          : asked === "/api/sources" ? { sources: ["https://catalog.test"] }
          : asked.startsWith("/api/catalog?") ? { apps: [{ name: "clock", version: stall ? "old" : "new" }] } : [];
        if (!stall || asked !== url) return { ok: true, json: async () => body };
        signal = options?.signal;
        // Deliberately deliver a late completion even after cancellation.
        const wait = () => new Promise(resolve => {
          finish = () => resolve(stage === "headers" ? { ok: true, json: async () => body } : body);
        });
        return stage === "headers" ? wait() : { ok: true, json: wait };
      };
      await late.context.checkReachability();
      await flush();
      assert(finish, "the wake reload is in flight at " + url + " " + stage);
      late.context.afterRestart();
      assert.equal(signal.aborted, true, "restart aborts the superseded wake request");
      stall = false;
      await late.tick(9000);
      late.byId("device_name").value = "New draft";
      const recoveredReads = late.requests.length, recoveredReloads = late.reloads;
      finish();
      await flush();
      assert.equal(late.byId("device_name").value, "New draft", "a late response cannot replace the new draft");
      assert.equal(late.context.offered[0].app.version, "new", "a late catalog cannot replace the restart's catalog");
      assert.equal(late.requests.length, recoveredReads, "superseded reloads cannot start follow-up reads");
      assert.equal(vm.runInContext("Boolean(wakeReload)", late.context), false);
      await late.tick(5000);
      assert.equal(late.reloads, recoveredReloads, "superseded work cannot re-arm the wake reload");
      assert.equal(late.requests.length, recoveredReads + 1);
      assert.equal(late.byId("device_name").value, "New draft");
      assert.equal(late.requests.filter(request => request.options?.method === "POST").length, 1);
    }
  }
}

async function testPartialWakeStateReads() {
  for (const flow of ["wake", "startup", "restart"]) {for (const failedURL of ["/api/status", "/api/apps"]) {
    const test = page();
    useStateReaders(test);
    test.context.unreachable = true;
    await assert.rejects(test.context.ask("/api/settings", { method: "POST" }));
    let unavailable = true;
    test.context.fetchNext = async (url, options) => ({
      ok: !(unavailable && url === failedURL && options?.cache !== "no-store"), status: 503,
      json: async () => url === "/api/status" ? { wifi: "online" }
        : url === "/api/settings" ? { power_saving: 1, device_name: "Saved name", tz: "UTC1" } : [],
    });
    if (flow === "wake") await test.context.checkReachability();
    else if (flow === "startup") vm.runInContext(main.slice(main.indexOf("/* Initial connection")), test.context);
    else {
      test.context.afterRestart();
      await test.tick(9000);
    }
    await flush();
    assert.equal(test.asleep, false);
    assert.equal(test.byId("device_name").value, "Saved name");
    test.byId("device_name").value = "Unsaved name";
    for (let attempt = 0; attempt < 2; attempt++) {
      await test.tick(flow === "wake" ? 5000 : 2000);
      assert.equal(test.byId("device_name").value, "Unsaved name", flow + ": failed " + failedURL + " must not reload Settings");
    }
    unavailable = false;
    if (flow === "wake") {
      test.hide(true);
      test.hide(false);
    } else await test.tick(2000);
    await flush();
    assert.equal(test.byId("device_name").value, "Unsaved name");
    const count = url => test.requests.filter(request => request.url === url &&
      !request.options?.method && request.options?.cache !== "no-store").length;
    assert.equal(count("/api/settings"), 1, "successful settings are read once per wake cycle");
    assert.equal(count(failedURL), 4, "only the failed component is retried");
    assert.equal(count(failedURL === "/api/apps" ? "/api/status" : "/api/apps"), 1);
    assert.equal(test.requests.filter(request => request.options?.method === "POST").length, 1);
  }}
}

async function testWakeRequestDeadlines() {
  for (const stage of ["headers", "body"]) {for (const refusals of [0, 2]) {
    const test = page();
    useStateReaders(test);
    useCatalogReader(test);
    test.context.unreachable = true;
    await assert.rejects(test.context.ask("/api/settings", { method: "POST" }));
    const catalogSignals = [];
    let lastAttempts = 0;
    test.context.fetchNext = async (url, options) => {
      if (url.startsWith("/api/catalog?")) {
        catalogSignals.push(options.signal);
        const refused = url.endsWith("=3") && lastAttempts++ < refusals;
        const body = refused ? { error: "Device busy." } : { apps: [{ name: "app" + url.slice(-1), version: "1" }] };
        const response = { ok: !refused, status: refused ? 503 : 200, json: async () => body };
        const wait = () => new Promise((resolve, reject) => {
          options.signal.addEventListener("abort", () => reject(options.signal.reason), { once: true });
          test.context.setTimeout(() => resolve(stage === "headers" ? response : body), 3000);
        });
        return stage === "headers" ? wait() : { ...response, json: wait };
      }
      return { ok: true, json: async () => url === "/api/status" ? { wifi: "online" }
        : url === "/api/settings" ? { power_saving: 0, tz: "UTC1" }
        : url === "/api/sources" ? { sources: [0, 1, 2, 3].map(index => "https://catalog" + index + ".test") } : [] };
    };
    await test.context.checkReachability();
    await flush();
    await test.advance(refusals ? 24000 : 12000);
    assert.equal(vm.runInContext('stateOf("catalog")', test.context), "ready",
      "three-second requests must finish even when all sources and retries take more than ten seconds");
    assert.equal(test.context.offered.length, 4);
    assert.equal(catalogSignals.length, 4 + refusals);
    assert.equal(new Set(catalogSignals).size, 4 + refusals, "every request, including an explicit retry, has its own deadline");
    assert(catalogSignals.every(signal => !signal.aborted));
    assert(!test.messages.some(message => message.kind === "error"), "healthy responses produce no timeout errors");
    assert.equal(test.timers.size, 0, "completed requests release all deadlines and wake work");
  }}
}

async function testChangedSourcesDuringWake() {
  for (const pending of [false, true]) {
    const test = page();
    useStateReaders(test);
    useCatalogReader(test);
    test.context.unreachable = true;
    await assert.rejects(test.context.ask("/api/settings", { method: "POST" }));
    let changed = false, finish;
    test.context.fetchNext = async url => {
      if (!changed && url === "/api/catalog?source=1") {
        const failure = { ok: false, status: 502, json: async () => ({ error: "Invalid catalog entry." }) };
        return pending ? new Promise(resolve => { finish = () => resolve(failure); }) : failure;
      }
      return { ok: true, json: async () => url === "/api/status" ? { wifi: "online" }
        : url === "/api/settings" ? { power_saving: 0, device_name: "Saved name", tz: "UTC1" }
        : url === "/api/sources" ? { sources: ["https://first.test", "https://" + (changed ? "new" : "old") + ".test"] }
        : url.startsWith("/api/catalog?") ? { apps: [{ name: "app" + url.slice(-1), version: changed ? "new" : "old" }] } : [] };
    };
    await test.context.checkReachability();
    await flush();
    test.byId("device_name").value = "Draft";
    test.context.invalidateCatalogs();
    changed = true;
    if (finish) finish();
    await flush();
    await test.tick(5000);
    assert.equal(test.byId("device_name").value, "Draft");
    assert.equal(test.requests.filter(request => request.url === "/api/settings" && !request.options?.method).length, 1);
    assert.equal(test.requests.filter(request => request.url === "/api/sources").length, 2);
    assert.equal(test.context.sources[1], "https://new.test");
    assert(test.context.offered.every(offer => offer.app.version === "new"), "changed sources discard cached catalog results");
    assert.equal(test.context.offered.length, 2);
    assert.equal(test.timers.size, 0);
  }
}

const mutations = test => test.requests.filter(request => request.options?.method === "POST");

function leaveAction(test, how) {
  if (how === "section") {
    test.context.location.hash = "#device";
    test.context.window.listeners.hashchange();
  } else if (how === "page") test.context.window.listeners.pagehide();
  else if (how === "dialog") test.byId("app-dialog").close();
  else test.byId("asleep").listeners.cancel({ preventDefault() {} });
}

function settingsAction(test, application = false) {
  useStateReaders(test);
  test.context.loadRemoved = async () => {};
  if (application) {
    test.byId("app-dialog").showModal();
    Object.assign(test.context, { appDialogGeneration: 1, appInDialog: { name: "weather" } });
    const fields = [{ value: "My forecast", dataset: { key: "title", type: "text" } },
      { value: "my-secret", dataset: { key: "token", type: "secret" } }];
    test.byId("app-fields").querySelectorAll = selector => selector.includes("place") ? [] : fields;
    vm.runInContext(apps.slice(apps.indexOf('byId("app-settings").addEventListener')), test.context);
    return () => test.byId("app-settings").listeners.submit({ preventDefault() {}, submitter: test.byId("save") });
  }
  const source = read("js/settings.js");
  vm.runInContext(source.slice(source.indexOf("function saveSettings("), source.indexOf("/* The time pane")), test.context);
  test.byId("device_name").value = "My desk";
  test.byId("default_app").value = "weather";
  test.byId("menu_idle_min").value = "15";
  test.byId("power_saving").value = "0"; // The saved setting, not this draft, decides whether to wait.
  return () => test.byId("general").listeners.submit({ preventDefault() {}, submitter: test.byId("save") });
}

async function testSaveBeforeWake() {
  for (const application of [false, true]) {
    for (const leave of [null, "section", "escape", "page", ...(application ? ["dialog"] : [])]) {
      const test = page(), save = settingsAction(test, application);
      test.context.unreachable = true;
      const saving = save();
      await flush();
      assert.equal(test.asleep, true);
      assert.equal(mutations(test).length, 0, "Save checks reachability before sending values");
      assert.equal(test.messages.length, 0, "no toast or error while waiting");
      assert.equal(test.reloads, 0);
      await save(); // Duplicate submission while waiting must not send a second Save.
      if (leave) { leaveAction(test, leave); await flush(); }
      test.context.unreachable = false;
      await test.context.checkReachability();
      await flush();
      if (!leave) {
        assert.equal(test.asleep, false);
        assert.equal(test.reloads, 0, "a pending Save replaces the wake reload");
        assert.equal(mutations(test).length, 1);
        const request = mutations(test)[0];
        assert.equal(request.url, application ? "/api/apps/settings?app=weather" : "/api/settings");
        assert.deepEqual(JSON.parse(request.options.body), application ? { title: "My forecast", token: "my-secret" }
          : { device_name: "My desk", default_app: "weather", menu_idle_min: 15, power_saving: 0 });
        await test.tick(1400);
      }
      await saving;
      await test.context.checkReachability();
      assert.equal(mutations(test).length, leave ? 0 : 1, "leaving drops Save; waking runs it once");
    }
    const off = page(0), save = settingsAction(off, application);
    off.context.unreachable = true;
    await save();
    assert.equal(off.asleep, false);
    assert.equal(mutations(off).length, 1, "saving off sends immediately as before");
    assert.deepEqual(off.messages, [{ text: "Device unreachable.", kind: "error" }]);
    assert.equal(off.requests.length, 1, "saving off has no preflight");
  }
}

async function testEscapePreservesWake() {
  for (const application of [false, true]) {for (const response of ["probe", "request"]) {
    const test = page(), save = settingsAction(test, application);
    test.context.unreachable = true;
    const saving = save();
    await flush();
    assert.equal(test.asleep, true, "Save waits for wake behind the sleep screen");
    assert.equal(mutations(test).length, 0);
    const requests = test.requests.length;
    for (let press = 0; press < 2; press++) {
      let prevented = false;
      test.byId("asleep").listeners.cancel({ preventDefault() { prevented = true; } });
      if (!prevented) test.byId("asleep").close();
      await flush();
      assert.equal(prevented, true, "Escape prevents the browser from dismissing the sleep screen");
      assert.equal(test.asleep, true, "Escape drops the pending Save but keeps the sleep screen open");
      assert.equal(test.byId("asleep").opens, 1, "Escape must not close and reopen the modal");
    }
    await saving;
    assert.equal(test.requests.length, requests, "Escape sends no request");
    assert.equal(test.reloads, 0, "state reload waits for an answer");
    assert([...test.timers.values()].some(timer => timer.delay === 5000), "reachability checks continue");
    if (application) assert.equal(test.byId("app-dialog").open, true, "Escape leaves the underlying form open");
    test.context.unreachable = false;
    // The device answers before another failed probe can show the screen again.
    if (response === "probe") await test.context.checkReachability();
    else await test.context.ask("/api/log");
    await flush();
    assert.equal(test.asleep, false, "the next response closes the sleep screen");
    assert.equal(test.reloads, 1, "wake reloads state after Escape cancelled the action");
    for (const url of ["/api/status", "/api/settings", "/api/apps"]) {
      assert.equal(test.requests.filter(request => request.url === url && request.options?.cache !== "no-store").length,
        1, "wake reloads " + url + " once");
    }
    assert.equal(test.loads.filter(url => url === "catalog").length, 1);
    await test.context.checkReachability();
    await flush();
    assert.equal(test.reloads, 1, "later responses do not repeat the wake reload");
    assert.equal(mutations(test).length, 0, "wake never sends the cancelled Save");
  }}
}

function installAction(test) {
  Object.assign(test.context, {
    installed: [], isCurrentOffer: () => true, compatibilityProblem: () => "",
    appUpdateAvailable: () => true, offerSays: offer => offer.app.title,
  });
  vm.runInContext(apps.slice(apps.indexOf("const appInstallQueue"), apps.indexOf("/* An icon is")), test.context);
  const offer = { source: 2, app: { name: "weather", title: "Weather", version: "0.2.1",
    files: [{ name: "app.wasm", sha256: "chosen-file" }] } };
  test.byId("install").textContent = "Install";
  return { offer, start: () => test.context.install(test.byId("install"), offer) };
}

async function testInstallBeforeWake() {
  for (const leave of [null, "section", "escape", "page"]) {
    const test = page(), { offer, start } = installAction(test);
    test.context.unreachable = true;
    const installing = start();
    assert.strictEqual(start(), installing);
    await flush();
    assert.equal(test.asleep, true);
    assert.equal(test.messages.length, 0, "Install has not started while the device sleeps");
    assert.equal(mutations(test).length, 0);
    if (leave) {
      // A pending Update all uses the same queue; leaving drops every unsent member.
      const queued = test.context.install(null, { source: 0, app: { name: "clock", version: "0.2.1" } }, false);
      leaveAction(test, leave);
      await flush();
      assert.equal(await queued, false);
    }
    test.context.unreachable = false;
    await test.context.checkReachability();
    await flush();
    if (!leave) {
      assert.equal(test.asleep, false);
      assert.equal(test.reloads, 0, "wake cannot replace the chosen catalog offer");
      assert.equal(mutations(test).length, 1);
      assert.equal(mutations(test)[0].url, "/api/apps/install?source=2&app=weather");
      assert.deepEqual(JSON.parse(mutations(test)[0].options.body), {
        files: offer.app.files, version: "0.2.1", approved_authorities: 0,
      });
      await test.tick(1400);
    }
    assert.equal(await installing, !leave);
    await test.context.checkReachability();
    assert.equal(mutations(test).length, leave ? 0 : 1);
  }
  const off = page(0), { start } = installAction(off);
  off.context.unreachable = true;
  assert.equal(await start(), false);
  assert.equal(off.asleep, false);
  assert.equal(off.requests.length, 1);
  assert.equal(mutations(off).length, 1);
  assert(off.messages.some(message => message.kind === "error" && /Device unreachable/.test(message.text)));
}

function firmwareAction(test, release) {
  const header = new Uint8Array(512), view = new DataView(header.buffer), layout = 1234;
  header[0] = 0xe9;
  view.setUint32(32, 0xabcd5432, true);
  header.set(new TextEncoder().encode("0.2.1"), 48);
  header.set(new TextEncoder().encode("perinkpheral"), 80);
  view.setUint32(288, 0x54524150, true);
  view.setUint32(292, layout, true);
  const image = new Blob([header]), url = "https://firmware.test/chosen.bin";
  const current = { mode: "application", ota_protocol: 1, partition_table: layout,
    firmware: "0.2.1", image_id: "00".repeat(32), on_probation: false, boot_id: 7 };
  test.context.status = { ...current };
  test.context.fetchNext = async (asked, options) => {
    if (test.context.unreachable) throw TypeError("Failed to fetch");
    if (asked.startsWith("https://")) return { ok: true, blob: async () => image };
    if (options?.method === "POST") current.mode = asked.endsWith("recovery") ? "recovery" : "application";
    return { ok: true, json: async () => ({ ...current }) };
  };
  vm.runInContext(device.slice(device.indexOf("/* ---- firmware ---- */"), device.indexOf('/* "0.1.0"')), test.context);
  vm.runInContext(device.slice(device.indexOf("let latestImage"), device.indexOf("/* ---- screenshot ---- */")), test.context);
  test.byId("image").files = [image];
  vm.runInContext('latestImage = { url: "https://firmware.test/chosen.bin", size: 512 }', test.context);
  return { image, url, start: () => release ? test.byId("ota-update").listeners.click()
    : test.byId("custom-firmware").listeners.submit({ preventDefault() {} }) };
}

async function testFirmwareBeforeWake() {
  for (const release of [false, true]) {
    for (const leave of [null, "section", "escape", "page"]) {
      const test = page(), action = firmwareAction(test, release);
      test.context.unreachable = true;
      action.start();
      await flush();
      action.start();
      await flush();
      assert.equal(test.asleep, true);
      assert.equal(test.byId("updating").open, false, "no half-started update screen");
      assert.equal(mutations(test).length, 0);
      assert.equal(test.messages.length, 0);
      assert(test.requests.every(request => request.url === "/api/status"), "the image download also waits");
      test.byId("image").files = [new Blob([])];
      vm.runInContext('latestImage = { url: "https://firmware.test/replaced.bin", size: 0 }', test.context);
      if (leave) { leaveAction(test, leave); await flush(); }
      test.context.unreachable = false;
      await test.context.checkReachability();
      await flush();
      if (!leave) {
        assert.equal(test.asleep, false);
        assert.equal(test.byId("updating").open, true);
        assert.equal(test.reloads, 0);
        await test.tick(2000); // Recovery is ready; upload the captured image.
        assert.deepEqual(mutations(test).map(request => request.url), ["/api/ota/recovery", "/api/ota"]);
        assert.strictEqual(mutations(test)[1].options.body, action.image);
        test.context.unreachable = true;
        await test.context.checkReachability();
        await assert.rejects(test.context.ask("/api/apps"));
        assert.equal(test.asleep, false, "an upload under way keeps its own screen");
        test.context.unreachable = false;
        await test.tick(2000);
      }
      await test.context.checkReachability();
      assert.equal(mutations(test).length, leave ? 0 : 2);
      assert.deepEqual(test.requests.filter(request => request.url.startsWith("https://")).map(request => request.url),
        !leave && release ? [action.url] : []);
    }
    const off = page(0), action = firmwareAction(off, release);
    off.context.unreachable = true;
    action.start();
    await flush();
    assert.equal(off.asleep, false);
    assert.equal(off.byId("updating").open, true, "saving off starts the updater as before");
    assert.equal(off.requests[0].url, release ? action.url : "/api/ota/recovery");
  }
}

async function testActionProbe() {
  for (const leave of [null, "section", "escape"]) {
    const test = page(), save = settingsAction(test);
    let finishProbe, signal;
    test.context.fetchNext = (_url, options) => new Promise(resolve => {
      signal = options.signal;
      finishProbe = () => resolve({ ok: true, json: async () => ({}) });
    });
    const saving = save();
    await flush();
    if (leave === "section") leaveAction(test, leave);
    else {
      // A real fetch rejects on abort; a late result is ignored even if it does not.
      await test.tick(2000);
      assert.equal(signal.aborted, true);
      if (leave) leaveAction(test, leave);
    }
    finishProbe();
    await flush();
    if (leave) {
      await saving;
      assert.equal(mutations(test).length, 0, "a late probe cannot revive abandoned work");
    } else {
      test.context.fetchNext = null;
      await test.context.checkReachability();
      await flush();
      await test.tick(1400);
      await saving;
      assert.equal(mutations(test).length, 1);
    }
  }
}

async function testOtherDeviceActions() {
  for (const url of ["/api/restart", "/api/reset", "/api/wifi", "/api/apps/remove?app=weather"]) {
    for (const leave of [false, true]) {
      const test = page();
      test.context.unreachable = true;
      const options = { method: "POST", body: JSON.stringify({ ssid: "My Wi-Fi", password: "my-password" }) };
      const acting = test.context.send(test.byId("save"), url, options);
      await flush();
      assert.equal(test.asleep, true, url);
      assert.equal(mutations(test).length, 0);
      assert.equal(test.messages.length, 0, "even device-confirmation notices wait for wake");
      if (leave) leaveAction(test, "section");
      test.context.unreachable = false;
      await test.context.checkReachability();
      await flush();
      if (!leave) {
        assert.equal(mutations(test).length, 1);
        assert.strictEqual(mutations(test)[0].options, options);
        await test.tick(1400);
      }
      assert.equal(await acting, !leave);
      await test.context.checkReachability();
      assert.equal(mutations(test).length, leave ? 0 : 1);
    }
  }
  for (const leave of [false, true]) {
    const test = page();
    let captures = 0;
    test.context.captureScreen = () => { captures++; };
    vm.runInContext(device.slice(device.indexOf("async function press("), device.indexOf("/* A press as")), test.context);
    test.context.unreachable = true;
    const pressing = test.context.press(4, true);
    await flush();
    assert.equal(test.asleep, true);
    assert.equal(captures, 0);
    if (leave) leaveAction(test, "section");
    test.context.unreachable = false;
    await test.context.checkReachability();
    await pressing;
    assert.equal(captures, leave ? 0 : 1);
    assert.deepEqual(mutations(test).map(request => request.url), leave ? [] : ["/api/dev/button?button=4&press=long"]);
  }
}

async function testActionSupersedesWake() {
  const test = page(), save = settingsAction(test);
  test.context.unreachable = true;
  await assert.rejects(test.context.ask("/api/apps"));
  let oldSettings, oldSignal;
  test.context.fetchNext = async (url, options) => {
    if (url === "/api/settings") {
      oldSignal = options.signal;
      return new Promise(resolve => {
        oldSettings = () => resolve({ ok: true, json: async () => ({ power_saving: 1, device_name: "Old saved name" }) });
      });
    }
    return { ok: true, json: async () => url === "/api/status" ? { wifi: "online" } : [] };
  };
  await test.context.checkReachability();
  await flush();
  assert(oldSettings, "a wake reload is already pending");
  test.context.fetchNext = null;
  const saving = save();
  await flush();
  assert.equal(oldSignal.aborted, true, "Save supersedes the old wake reload");
  oldSettings();
  await flush();
  assert.equal(test.byId("device_name").value, "My desk", "late wake data cannot overwrite the pending draft");
  assert.equal(mutations(test).length, 0);
  test.context.unreachable = false;
  await test.context.checkReachability();
  await flush();
  assert.equal(JSON.parse(mutations(test)[0].options.body).device_name, "My desk");
  await test.tick(1400);
  await saving;
  await test.context.checkReachability();
  assert.equal(mutations(test).length, 1);
}

async function testActionTimeoutAndRefusal() {
  for (const timeout of [false, true]) {
    const test = page(), save = settingsAction(test);
    test.context.fetchNext = async (_url, options) => timeout
      ? new Promise((resolve, reject) => options.signal.addEventListener("abort", () => reject(options.signal.reason)))
      : { ok: false, status: 503, json: async () => ({ error: "Device busy." }) };
    const saving = save();
    await flush();
    if (timeout) {
      await test.tick(2000);
      assert.equal(test.asleep, true);
      assert.equal(mutations(test).length, 0);
      test.context.fetchNext = null;
      await test.context.checkReachability();
      await flush();
      await test.tick(1400);
    } else {
      assert.equal(test.asleep, false, "an HTTP refusal still proves reachability");
      assert.deepEqual(test.messages, [{ text: "Device busy.", kind: "error" }]);
    }
    await saving;
    assert.equal(mutations(test).length, 1);
  }
  const test = page(), save = settingsAction(test);
  test.context.fetchNext = async (url, options) => {
    if (options?.method === "POST") throw TypeError("Failed to fetch");
    return { ok: true, json: async () => url === "/api/settings" ? { power_saving: 1 } : [] };
  };
  await save();
  assert.equal(mutations(test).length, 1);
  await test.context.checkReachability();
  await flush();
  assert.equal(mutations(test).length, 1, "a lost mutation response is never replayed after wake");
}

async function testWakeRestoresSourcesForm() {
  for (const wifi of ["online", "setup"]) {for (const draft of [false, true]) {
    const test = page();
    useCatalogReader(test);
    test.context.sayState = (box, state) => { box.state = state; };
    test.context.editableList = (box, { values }) => {
      box.replaceChildren(...values);
      box.values = () => box.options.slice(1);
      box.state = "ready";
    };
    const rows = test.byId("source-rows");
    if (draft) test.context.editableList(rows, { values: ["https://official.test", "https://draft.test"] });
    test.context.unreachable = true;
    await assert.rejects(test.context.loadSources(!draft));
    assert.equal(test.asleep, true);
    if (!draft) assert.equal(rows.state, "failed");
    test.context.fetchNext = async url => ({ ok: true, json: async () => url === "/api/status"
      ? { wifi, usb_host: false } : url === "/api/settings" ? { power_saving: 1 }
      : url === "/api/sources" ? { sources: ["https://official.test", "https://stored.test"] }
      : url.startsWith("/api/catalog?") ? { apps: [] } : [] });
    await test.context.checkReachability();
    await flush();
    assert.equal(test.asleep, false);
    assert.equal(typeof rows.values, "function", "wake constructs the Sources form after its first read failed");
    assert.equal(rows.state, "ready", "the recovered form replaces Could not load");
    assert.deepEqual(rows.values(), [draft ? "https://draft.test" : "https://stored.test"],
      "wake keeps existing source drafts and renders stored values only when there is no form");
    Object.assign(test.context, { pendingAppInstalls: new Map(), catalogAddress: value => value });
    const start = apps.indexOf('byId("sources").addEventListener');
    vm.runInContext(apps.slice(start, apps.indexOf('byId("refresh-catalogs").addEventListener', start)), test.context);
    const saving = test.byId("sources").listeners.submit({ preventDefault() {}, submitter: test.byId("save") });
    await flush();
    assert.equal(mutations(test).length, 1, "Save is usable after the form recovers");
    assert.equal(mutations(test)[0].url, "/api/sources");
    assert.deepEqual(JSON.parse(mutations(test)[0].options.body), {
      sources: [draft ? "https://draft.test" : "https://stored.test"],
    });
    await test.tick(1400);
    await saving;
  }}
}

async function testWakeRetriesGlyphs() {
  for (const recovery of ["retry", "in-flight", "refused"]) {
    const test = page();
    Object.assign(test.context, { sources: ["https://catalog.test"], sectionShown: [], currentSection: () => "settings" });
    test.byId("language").classList.contains = name => name === "current";
    let created = 0;
    test.context.document.createElement = () => test.byId("created-" + created++);
    test.context.sayState = (box, state) => { box.state = state; };
    vm.runInContext('loadState.status = loadState.sources = "ready";', test.context);
    const settings = read("js/settings.js");
    vm.runInContext(settings.slice(settings.indexOf("let glyphsAsked")), test.context);
    let fail = true, finishGlyphs;
    test.context.fetchNext = async url => {
      if (url === "/api/glyphs") {
        if (fail) throw TypeError("Failed to fetch");
        if (recovery === "in-flight") {
          return new Promise(resolve => {
            finishGlyphs = () => resolve({ ok: true, json: async () => ({ packs: [] }) });
          });
        }
        return { ok: true, json: async () => ({ packs: [] }) };
      }
      return { ok: true, json: async () => url.endsWith("/glyphs/index.json")
        ? [{ name: "cyrillic", title: "Cyrillic", languages: "Russian", file: "cyrillic.glyphs" }]
        : url === "/api/status" ? { wifi: "online", usb_host: false }
        : url === "/api/settings" ? { power_saving: 1 } : [] };
    };
    test.context.wantGlyphs();
    await flush();
    assert.equal(test.asleep, true);
    assert.equal(vm.runInContext('stateOf("glyphs")', test.context), "failed");
    fail = recovery === "refused";
    const pending = recovery === "in-flight" ? test.context.loadGlyphs() : null;
    await flush();
    await test.context.checkReachability();
    await flush();
    const count = url => test.requests.filter(request => request.url === url).length;
    assert.equal(count("/api/glyphs"), 2, "wake retries failed glyphs and shares an existing refresh");
    assert.equal(count("https://catalog.test/glyphs/index.json"), 2, "sharing also avoids a duplicate glyph index read");
    if (pending) {
      assert.equal(vm.runInContext("Boolean(wakeReloading)", test.context), true,
        "the wake reload includes the unfinished glyph refresh");
      finishGlyphs();
      await pending;
      await flush();
    }
    if (recovery === "refused") {
      fail = false;
      await test.tick(5000);
      assert.equal(count("/api/glyphs"), 3, "a later wake probe retries only unfinished work");
    }
    assert.equal(vm.runInContext('stateOf("glyphs")', test.context), "ready");
    assert.equal(test.byId("glyph-rows").options[0].options[0].options[0].textContent, "Cyrillic",
      "the pack list replaces the failure without another user click");
    assert.equal(count("/api/settings"), 1, "glyph retries keep successful device reads");
    const reads = count("/api/glyphs");
    await test.tick(5000);
    assert.equal(count("/api/glyphs"), reads, "successful glyph loading is not repeated by later probes");
  }
}

async function testLogRefreshBeforeWake() {
  const log = read("js/log.js");
  for (const leave of [null, "section", "escape", "page"]) {
    const test = page();
    test.context.location.hash = "#log";
    let displayed = [];
    test.context.drawLog = () => { displayed = Array.from(vm.runInContext("logLines", test.context), line => line.text); };
    test.context.addLogLines = lines => {
      test.context.newLines = lines;
      vm.runInContext("logLines.push(...newLines)", test.context);
      test.context.drawLog();
    };
    test.byId("follow-log").getAttribute = () => "false";
    vm.runInContext(log.slice(log.indexOf("const LOG_EVERY_MS"), log.indexOf("/* The time of day")) +
      log.slice(log.indexOf("async function readLogNow()"), log.indexOf("async function followLog()")) +
      log.slice(log.indexOf('byId("load-log")'), log.indexOf('byId("follow-log").addEventListener')), test.context);
    assert.equal(vm.runInContext("isFollowing()", test.context), false);
    vm.runInContext('logLines.push({ text: "Kept line" }); drawLog();', test.context);
    test.byId("load-log").textContent = "Refresh";
    test.byId("load-log").disabled = false;
    test.context.unreachable = true;
    const refreshing = test.byId("load-log").listeners.click({ target: test.byId("load-log") });
    await flush();
    assert.equal(test.asleep, true);
    assert.deepEqual(displayed, ["Kept line"], "manual Refresh keeps the displayed log while waiting for wake");
    const logReads = () => test.requests.filter(request => request.url.startsWith("/api/log"));
    assert.equal(logReads().length, 0, "manual Refresh has not started before wake");
    assert.equal(test.messages.length, 0);
    if (leave) { leaveAction(test, leave); await flush(); }
    test.context.fetchNext = async url => ({ ok: true, headers: { get: name => name === "X-Log-End" ? "50" : "boot" },
      text: async () => "I (1000) app: Fresh line\n", json: async () => url === "/api/status"
        ? { wifi: "online", usb_host: false } : url === "/api/settings" ? { power_saving: 1 } : [] });
    await test.context.checkReachability();
    await refreshing;
    await flush();
    assert.equal(logReads().length, leave ? 0 : 1, "wake runs Refresh once unless it was cancelled");
    assert.deepEqual(displayed, [leave ? "Kept line" : "Fresh line"]);
    assert.equal(test.byId("load-log").disabled, false);
    if (!leave) assert.equal(logReads()[0].url, "/api/log", "manual Refresh reads the whole log");
    await test.context.checkReachability();
    assert.equal(logReads().length, leave ? 0 : 1, "later responses cannot replay Refresh");
  }
}

async function testActionAfterSavingStops() {
  for (const power of [0, 2]) {for (const stage of ["headers", "body"]) {
    const test = page();
    useStateReaders(test);
    test.context.loadRemoved = async () => {};
    test.context.unreachable = true;
    await assert.rejects(test.context.ask("/api/log"));
    let finishOldApps, oldSignal, removed = false;
    test.context.fetchNext = async (url, options) => {
      if (options?.method === "POST") {
        assert.equal(url, "/api/apps/remove?app=weather");
        removed = true;
        return { ok: true, json: async () => ({ ok: "Removed." }) };
      }
      if (url === "/api/apps" && !removed) {
        oldSignal = options.signal;
        const body = [{ name: "weather", title: "Weather", settings: [] }];
        const wait = () => new Promise(resolve => {
          // Deliver a stale completion even after cancellation, as a queued body can do.
          finishOldApps = () => resolve(stage === "headers" ? { ok: true, json: async () => body } : body);
        });
        return stage === "headers" ? wait() : { ok: true, json: wait };
      }
      return { ok: true, json: async () => url === "/api/status" ? { wifi: "online", usb_host: true }
        : url === "/api/settings" ? { power_saving: power, tz: "UTC1" } : [] };
    };
    await test.context.checkReachability();
    await flush();
    assert(finishOldApps, "the wake app list is unfinished");
    assert.equal(vm.runInContext("savingBattery()", test.context), false);
    const removing = test.context.send(test.byId("remove"), "/api/apps/remove?app=weather", { method: "POST" })
      .then(done => { if (done) return test.context.loadApps(); });
    await flush();
    await test.tick(1400);
    await removing;
    assert.equal(test.context.installed.length, 0, "Remove refreshes the app list");
    finishOldApps();
    await flush();
    assert.equal(test.context.installed.length, 0,
      `saving ${power}, delayed ${stage}: an old wake response cannot restore the removed app`);
    assert.equal(oldSignal.aborted, true, "the action cancels wake reads before bypassing its preflight");
    assert.equal(vm.runInContext("wakeReload", test.context), null);
    assert.equal(mutations(test).length, 1);
  }}
}

async function testCancelledActionStillReloads() {
  for (const leave of ["section", "dialog"]) {for (const response of ["probe", "request"]) {
    const test = page(), save = settingsAction(test, leave === "dialog");
    test.context.unreachable = true;
    const saving = save();
    await flush();
    assert.equal(test.asleep, true);
    leaveAction(test, leave);
    await saving;
    assert.equal(vm.runInContext("pendingAction", test.context), null, "leaving drops the pending Save");
    assert.equal(test.reloads, 0, "cancellation waits for an answer before refreshing state");
    test.context.unreachable = false;
    // No further failed probe occurs before this answer.
    if (response === "probe") await test.context.checkReachability();
    else await test.context.ask("/api/log");
    await flush();
    assert.equal(test.asleep, false);
    assert.equal(test.reloads, 1, `${leave}: the next ${response} still reloads state after cancellation`);
    for (const url of ["/api/status", "/api/settings", "/api/apps"])
      {assert.equal(test.requests.filter(request => request.url === url && request.options?.cache !== "no-store").length, 1);}
    assert.deepEqual(test.loads, ["catalog"]);
    await test.context.checkReachability();
    await flush();
    assert.equal(test.reloads, 1, "later answers do not repeat the wake refresh");
    assert.equal(mutations(test).length, 0, "the cancelled Save is never sent");
  }}
}

async function testIndependentGlyphWakeReads() {
  for (const url of ["https://catalog.test/glyphs/index.json", "/api/glyphs"]) {
    for (const failure of ["refused", "network", "headers", "body"]) {for (const beforeWake of [false, true]) {
      const test = page();
      useCatalogReader(test);
      Object.assign(test.context, { sources: ["https://catalog.test"], sectionShown: [], currentSection: () => "settings" });
      test.byId("language").classList.contains = name => name === "current";
      let created = 0;
      test.context.document.createElement = () => test.byId("created-" + created++);
      test.context.sayState = (box, state) => { box.state = state; };
      vm.runInContext('loadState.status = loadState.sources = "ready";', test.context);
      const settings = read("js/settings.js");
      vm.runInContext(settings.slice(settings.indexOf("let glyphsAsked")), test.context);
      if (beforeWake) vm.runInContext('loadState.glyphs = "ready";', test.context);
      let failing = true, signal;
      const stalled = ["headers", "body"].includes(failure);
      test.context.fetchNext = async (asked, options) => {
        if (asked === "/api/log") throw TypeError("Failed to fetch");
        const body = asked.endsWith("/glyphs/index.json")
          ? [{ name: "cyrillic", title: "Cyrillic", languages: "Russian", file: "cyrillic.glyphs" }]
          : asked === "/api/glyphs" ? { packs: [] }
          : asked === "/api/status" ? { wifi: "online", usb_host: false }
          : asked === "/api/settings" ? { power_saving: 0 }
          : asked === "/api/sources" ? { sources: ["https://catalog.test"] }
          : asked.startsWith("/api/catalog?") ? { apps: [{ name: "clock", version: "1" }] } : [];
        if (failing && asked === url) {
          if (failure === "network") throw TypeError("Failed to fetch");
          if (failure === "refused") return { ok: false, status: 503, json: async () => ({ error: "Device busy." }) };
          signal = options?.signal;
          const wait = () => new Promise((resolve, reject) => {
            signal?.addEventListener("abort", () => reject(signal.reason), { once: true });
          });
          return failure === "headers" ? wait() : { ok: true, json: wait };
        }
        return { ok: true, json: async () => body };
      };
      const pending = beforeWake ? test.context.loadGlyphs().catch(() => {}) : null;
      await flush();
      await assert.rejects(test.context.ask("/api/log"));
      await test.context.checkReachability();
      await flush();
      assert.equal(vm.runInContext('stateOf("catalog")', test.context), "ready",
        `${url} ${failure}: glyph loading cannot block the catalog refresh`);
      assert.equal(test.context.offered[0].app.name, "clock");
      if (stalled) {
        assert(signal, "wake bounds glyph requests including an already pending refresh");
        assert.equal(test.requests.filter(request => request.url === url).length, 1, "wake shares the pending glyph request");
        await test.tick(10000);
        assert.equal(signal.aborted, true, "the deadline covers glyph headers and bodies");
      }
      if (pending) await pending;
      await flush();
      assert.equal(vm.runInContext("wakeReloading", test.context), null, "failed or timed-out glyph work releases the reload");
      assert.equal(vm.runInContext('stateOf("glyphs")', test.context), beforeWake ? "ready" : "failed",
        "a failed refresh preserves an already displayed pack list");
      const count = asked => test.requests.filter(request => request.url === asked).length;
      const attempts = count(url), indexReads = count("https://catalog.test/glyphs/index.json");
      const stateReads = ["/api/settings", "/api/apps", "/api/sources", "/api/catalog?source=0"].map(count);
      failing = false;
      await test.tick(5000);
      assert.equal(count(url), attempts + 1, "the scheduled wake check retries failed glyph work independently");
      assert.deepEqual(["/api/settings", "/api/apps", "/api/sources", "/api/catalog?source=0"].map(count), stateReads,
        "glyph retries do not repeat successful state or catalog requests");
      if (url === "/api/glyphs")
        {assert.equal(count("https://catalog.test/glyphs/index.json"), indexReads, "the successful index is kept for the retry");}
      assert.equal(vm.runInContext('stateOf("glyphs")', test.context), "ready");
      assert.equal(test.byId("glyph-rows").options[0].options[0].options[0].textContent, "Cyrillic");
      assert.equal(vm.runInContext("wakeReload", test.context), null);
      assert.equal(test.timers.size, 0, "all deadlines and retry timers finish with saving now disabled");
      assert.equal(mutations(test).length, 0);
    }}
  }
}

async function testAsleep() {
  await testIndependentGlyphWakeReads();
  await testCancelledActionStillReloads();
  await testActionAfterSavingStops();
  await testWakeRestoresSourcesForm();
  await testWakeRetriesGlyphs();
  await testLogRefreshBeforeWake();
  await testEscapePreservesWake();
  await testOtherDeviceActions();
  await testActionSupersedesWake();
  await testActionTimeoutAndRefusal();
  await testSaveBeforeWake();
  await testInstallBeforeWake();
  await testFirmwareBeforeWake();
  await testActionProbe();
  await testPartialWakeStateReads();
  await testWakeRequestDeadlines();
  await testChangedSourcesDuringWake();
  await testOrdinaryCatalogReads();
  await testStartupReadDeadlines();
  await testRestartConsumesWake();
  await testCatalogStartedBeforeSleep();
  await testWakeCatalogPreservesDrafts();
  await testWakeCatalogFollowup();
  await testStalledWakeReload();
  await testAutoAfterVisibilityGap();
  await testFailuresAndWake();
  await testReachability();
  await testWakeReloadRetry();
  await testQueuedConfirmations();
  await testWaitingFlows();
  await testStoppedUpdater();
  testWording();
  console.log("Battery-saving page: cancellation after saving stops, wake reload after abandoned actions, independent bounded glyph retries, Sources form recovery, shared glyph retries, manual log refresh, Escape preserves the sleep screen and wake reload, action preflight, preserved values, single execution, cancellation, saving off, per-read retries, per-request deadlines, changed sources, ordinary catalog waits, wake adoption, startup/restart deadlines, superseded wake reads, drafts, reachability, waiting flows and i18n passed.");
}
module.exports = testAsleep;
module.exports.reviewFindings = [testOrdinaryCatalogReads, testStartupReadDeadlines, testRestartConsumesWake];
module.exports.review5Findings = [testPartialWakeStateReads, testWakeRequestDeadlines];
module.exports.review6Findings = [testEscapePreservesWake];
module.exports.review7Findings = [testWakeRestoresSourcesForm, testWakeRetriesGlyphs, testLogRefreshBeforeWake];
module.exports.review8Findings = [testActionAfterSavingStops, testCancelledActionStillReloads, testIndependentGlyphWakeReads];
if (require.main === module) testAsleep().catch(error => { console.error(error); process.exitCode = 1; });
