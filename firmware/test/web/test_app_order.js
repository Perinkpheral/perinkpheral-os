// SPDX-License-Identifier: MIT
// Sorting the installed applications: drag placement, optimistic mode and order writes.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");
const read = name => fs.readFileSync(path.join(__dirname, "../../main/web/js", name), "utf8");
const apps = read("apps.js");
const between = (text, from, to) => text.slice(text.indexOf(from), text.indexOf(to, text.indexOf(from)));

/* The pure heart of the drag: a tile takes the place of the names before the gap. */
function testOrderAfterDrop() {
  const context = vm.createContext({});
  vm.runInContext(between(apps, "function orderAfterDrop(", "\nfunction wireTileDrag("), context);
  const order = ["a", "b", "c"].map(name => ({ name }));
  const names = list => list.map(have => have.name);
  assert.deepEqual(names(context.orderAfterDrop(order, "a", "c")), ["b", "a", "c"]);
  assert.deepEqual(names(context.orderAfterDrop(order, "a", null)), ["b", "c", "a"], "the gap at the end");
  assert.deepEqual(names(context.orderAfterDrop(order, "c", "a")), ["c", "a", "b"]);
  assert.deepEqual(names(context.orderAfterDrop(order, "a", "gone")), ["b", "c", "a"],
    "a name before the gap that is not there lands the tile last");
  assert.deepEqual(names(context.orderAfterDrop(order, "ghost", "c")), ["a", "b", "c"],
    "a name the order does not hold leaves it as it is");
  const kept = names(order);
  context.orderAfterDrop(order, "a", "c");
  assert.deepEqual(names(order), kept, "the order asked for is not changed in place");
}

function deferred() {
  let resolve, reject;
  const promise = new Promise((yes, no) => { resolve = yes; reject = no; });
  return { promise, resolve, reject };
}

function makeSortingContext(loadSettings, loadApps, ask) {
  const elements = new Map(), asked = [], toasts = [], drawn = [], loads = [];
  let context;
  const make = tag => ({
    tag, children: [], listeners: {}, attributes: {}, style: {}, disabled: false,
    append(...children) { this.children.push(...children); },
    setAttribute(name, value) { this.attributes[name] = value; },
    addEventListener(event, handler) { this.listeners[event] = handler; },
  });
  const byId = id => {
    if (!elements.has(id)) elements.set(id, make("div"));
    return elements.get(id);
  };
  const state = () => {
    const current = vm.runInContext(`({
      sorting: Boolean(sorting),
      saving: Boolean(sorting && sorting.saving),
      installed: installed.map(have => have.name),
      menuOrder: settings.menu_order || [],
    })`, context);
    return { ...current, installed: [...current.installed], menuOrder: [...current.menuOrder] };
  };
  context = vm.createContext({
    byId, pixels: () => ({}), t: text => text, translated: text => text,
    toast: (text, kind) => toasts.push({ text, kind }),
    ask: (url, options) => {
      asked.push({ url, body: options?.body });
      return ask(url, options);
    },
    post: body => ({ method: "POST", body: JSON.stringify(body) }),
    loadSettings: async (...args) => {
      loads.push({ type: "settings", args });
      return loadSettings(...args);
    },
    loadApps: async (...args) => {
      loads.push({ type: "apps", args });
      return loadApps(...args);
    },
    drawTiles: () => { drawn.push(true); },
    settings: { menu_order: ["b", "a", "c"] },
    installed: [{ name: "a" }, { name: "b" }, { name: "c" }],
  });
  vm.runInContext(between(apps, "function inMenuOrder(", "/* ---- sorting the installed applications ----"), context);
  vm.runInContext(between(apps, "/* ---- sorting the installed applications ----", "function drawTiles()"), context);
  return { context, state, asked, toasts, drawn, loads, elements };
}

async function testOptimisticStart() {
  const settingsRead = deferred(), appsRead = deferred();
  const freshSettings = { menu_order: ["c", "b", "a"] };
  const freshApps = [{ name: "a" }, { name: "b" }, { name: "c" }];
  const harness = makeSortingContext(
    () => settingsRead.promise,
    () => appsRead.promise.then(() => freshApps),
    () => { throw new Error("Unexpected write."); },
  );
  const starting = harness.context.startSorting();
  assert.equal(harness.state().sorting, true, "sort mode starts before the reads answer");
  assert.equal(harness.state().saving, false);
  assert.deepEqual(harness.state().installed, ["b", "a", "c"]);
  assert.equal(harness.drawn.length, 1, "the first redraw is immediate");
  settingsRead.resolve(freshSettings);
  appsRead.resolve();
  await starting;
  assert.deepEqual(harness.state().installed, ["c", "b", "a"],
    "an untouched draft follows the fresh menu order");
  assert.equal(harness.state().sorting, true);
  assert(harness.loads.some(load => load.type === "apps" && load.args[2] === true),
    "the background app read preserves the draft");
}

async function testRefreshFailure() {
  const pending = deferred();
  const harness = makeSortingContext(
    () => pending.promise,
    () => pending.promise,
    () => { throw new Error("Unexpected write."); },
  );
  const starting = harness.context.startSorting();
  assert.equal(harness.state().sorting, true);
  pending.reject(new Error("Device unreachable."));
  await starting;
  assert.equal(harness.state().sorting, false, "an untouched failed read restores the idle page");
  assert.deepEqual(harness.state().installed, ["a", "b", "c"]);
  assert.deepEqual(harness.state().menuOrder, ["b", "a", "c"]);
  assert.deepEqual(harness.toasts.map(message => message.text), ["Device unreachable."]);
}

async function testOptimisticSaveAndStaleRead() {
  const settingsRead = deferred(), appsRead = deferred(), write = deferred();
  const harness = makeSortingContext(
    () => settingsRead.promise,
    () => appsRead.promise.then(() => [{ name: "a" }, { name: "b" }, { name: "c" }]),
    () => write.promise,
  );
  const starting = harness.context.startSorting();
  harness.context.installed = [{ name: "c" }, { name: "a" }, { name: "b" }];
  const saving = harness.context.applyOrder();
  assert.equal(harness.state().sorting, true, "the sort session stays alive while its write is pending");
  assert.equal(harness.state().saving, true);
  assert.deepEqual(harness.state().menuOrder, ["c", "a", "b"], "the saved order is visible immediately");
  assert.equal(harness.asked.length, 1);
  assert.equal(harness.asked[0].url, "/api/apps/order");
  assert.deepEqual(JSON.parse(harness.asked[0].body).order, ["c", "a", "b"]);
  write.resolve({ ok: "Saved." });
  await saving;
  assert.equal(harness.state().sorting, false);
  assert.equal(harness.state().saving, false);
  assert.deepEqual(harness.state().menuOrder, ["c", "a", "b"]);
  assert.deepEqual(harness.toasts.map(message => message.text), ["Saved."]);
  settingsRead.resolve({ menu_order: ["a", "b", "c"] });
  appsRead.resolve();
  await starting;
  assert.equal(harness.state().sorting, false, "a read from the old session cannot restart sorting");
  assert.deepEqual(harness.state().menuOrder, ["c", "a", "b"], "a stale read cannot overwrite the saved order");
}

async function startForSave(ask) {
  const harness = makeSortingContext(
    async () => ({ menu_order: ["b", "a", "c"] }),
    async () => [{ name: "a" }, { name: "b" }, { name: "c" }],
    ask,
  );
  await harness.context.startSorting();
  harness.context.installed = [{ name: "c" }, { name: "a" }, { name: "b" }];
  return harness;
}

async function testOptimisticRollback() {
  const refused = deferred();
  const harness = await startForSave(() => refused.promise);
  const saving = harness.context.applyOrder();
  assert.equal(harness.state().saving, true);
  refused.reject(Object.assign(new Error("Invalid order."), { status: 400 }));
  await saving;
  assert.equal(harness.state().sorting, false);
  assert.equal(harness.state().saving, false);
  assert.deepEqual(harness.state().menuOrder, ["b", "a", "c"], "a refused write restores the old order");
  assert.equal(harness.toasts.at(-1).text, "Invalid order.");
  assert(harness.loads.filter(load => load.type === "apps").length >= 2, "a refused write reads the apps again");
}

async function testBusyAndAsleepKeepDraft() {
  for (const asleep of [false, true]) {
    const write = deferred();
    const harness = await startForSave(() => write.promise);
    const saving = harness.context.applyOrder();
    const error = asleep ? Object.assign(new Error("Asleep."), { deviceAsleep: true })
                         : Object.assign(new Error("Device busy."), { status: 503 });
    write.reject(error);
    await saving;
    assert.equal(harness.state().sorting, true);
    assert.equal(harness.state().saving, false);
    assert.deepEqual(harness.state().installed, ["c", "a", "b"], "a retryable refusal keeps the draft");
    assert.deepEqual(harness.state().menuOrder, ["b", "a", "c"]);
    assert.equal(harness.toasts.length, asleep ? 0 : 1);
    assert.equal(harness.elements.get("sort-apps").disabled, false);
  }
}

async function testReadAfterRetryDoesNotOverwriteDraft() {
  const settingsRead = deferred(), appsRead = deferred(), write = deferred();
  const harness = makeSortingContext(
    () => settingsRead.promise,
    () => appsRead.promise.then(() => [{ name: "a" }, { name: "b" }, { name: "c" }]),
    () => write.promise,
  );
  const starting = harness.context.startSorting();
  const saving = harness.context.applyOrder();
  write.reject(Object.assign(new Error("Device busy."), { status: 503 }));
  await saving;
  settingsRead.resolve({ menu_order: ["a", "b", "c"] });
  appsRead.resolve();
  await starting;
  assert.equal(harness.state().sorting, true);
  assert.deepEqual(harness.state().installed, ["b", "a", "c"]);
  assert.deepEqual(harness.state().menuOrder, ["b", "a", "c"]);
}

async function testFreshListInvalidatesSave() {
  const write = deferred();
  const harness = await startForSave(() => write.promise);
  const saving = harness.context.applyOrder();
  vm.runInContext("sorting = false", harness.context);
  harness.context.installed = [{ name: "a" }, { name: "b" }, { name: "c" }];
  write.resolve({ ok: "Saved." });
  await saving;
  assert.equal(harness.state().sorting, false);
  assert.equal(harness.toasts.length, 0, "an old write does not report over a fresh list");
  assert.equal(harness.elements.get("sort-apps").disabled, false);
}

/* While sorting, drawTiles takes the tiles as they stand and wires the drag;
   otherwise it follows the device's menu order. */
function testDrawTilesFollowsTheDraft() {
  const elements = new Map();
  const wire = [];
  const make = id => {
    const classes = new Set();
    return {
      id, children: [], attributes: {}, hidden: false, style: {},
      firstElementChild: { style: {} },
      classList: {
        toggle(name, on) { if (on) { classes.add(name); } else { classes.delete(name); } },
        contains(name) { return classes.has(name); },
      },
      setAttribute(name, value) { this.attributes[name] = value; },
      replaceChildren(...children) { this.children = children; },
    };
  };
  const byId = id => {
    if (!elements.has(id)) elements.set(id, make(id));
    return elements.get(id);
  };
  const context = vm.createContext({
    sorting: false, settings: { app_auto_update: false }, CATALOG_INSTALLED_MAX: 24,
    dragStop: null,
    t: text => text,
    installed: [{ name: "a" }, { name: "b" }], offered: [],
    inMenuOrder: list => list.slice().reverse(),
    tile: have => ({ name: have.name }),
    wireTileDrag: (box, have) => { wire.push(have.name); },
    updates: () => [], drawCatalog: () => {},
    byId, stateOf: () => "ready", sayState: () => {},
  });
  vm.runInContext(between(apps, "function drawTiles()", "/* Bulk and individual updates"), context);
  context.drawTiles();
  assert.deepEqual(byId("tiles").children.map(tile => tile.name), ["b", "a"],
    "the tiles follow the device's menu order");
  assert.equal(wire.length, 0);
  assert.equal(byId("tiles").classList.contains("sorting"), false,
    "the tiles carry no sorting class while the device orders them");
  context.sorting = true;
  context.drawTiles();
  assert.deepEqual(byId("tiles").children.map(tile => tile.name), ["a", "b"],
    "while sorting, the tiles stand as they were dragged");
  assert.deepEqual(wire, ["a", "b"], "every tile can be taken again");
  assert.equal(byId("sort-apps").attributes["aria-pressed"], "true");
  assert.equal(byId("tiles").classList.contains("sorting"), true,
    "the tiles carry the sorting class while they are dragged");
  wire.length = 0;
  context.sorting = { saving: true };
  context.drawTiles();
  assert.deepEqual(byId("tiles").children.map(tile => tile.name), ["b", "a"],
    "an optimistic save shows the saved order without enabling another drag");
  assert.equal(wire.length, 0);
  assert.equal(byId("sort-apps").attributes["aria-pressed"], "false");
  assert.equal(byId("tiles").classList.contains("sorting"), false);
  let stops = 0;
  context.dragStop = () => { stops++; };
  context.drawTiles();
  assert.equal(stops, 1, "a rebuild ends a drag under way before the tiles change");
}

async function test() {
  testOrderAfterDrop();
  testDrawTilesFollowsTheDraft();
  await testOptimisticStart();
  await testRefreshFailure();
  await testOptimisticSaveAndStaleRead();
  await testOptimisticRollback();
  await testBusyAndAsleepKeepDraft();
  await testReadAfterRetryDoesNotOverwriteDraft();
  await testFreshListInvalidatesSave();
  console.log("test_app_order: drag, optimistic sorting, rollback and stale answers passed.");
}

module.exports = test;
if (require.main === module) test().catch(error => { console.error(error); process.exitCode = 1; });
