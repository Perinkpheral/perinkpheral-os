// SPDX-License-Identifier: MIT
// Sorting the installed applications: where a dragged tile lands, the sort mode
// taking the tiles before the device answers, and the one write that sends the order.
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

/* The sort section in a context of its own. `answers` gives each URL a deferred answer;
   the device holds b, a, c as its menu's order. */
function sortingContext() {
  const elements = new Map();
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
  const answers = new Map(), asked = [], toasts = [], loads = [];
  let drawn = 0, appsState = "ready";
  const context = vm.createContext({
    byId, pixels: () => ({}), t: text => text, translated: text => text,
    toast: text => toasts.push(text),
    ask: (url, options) => {
      asked.push({ url, body: options?.body });
      if (!answers.has(url)) answers.set(url, deferred());
      return answers.get(url).promise;
    },
    post: body => ({ method: "POST", body: JSON.stringify(body) }),
    loadSettings: async () => { loads.push("settings"); },
    loadApps: async (...args) => { loads.push(["apps", ...args]); },
    drawTiles: () => { drawn++; },
    stateOf: () => appsState,
    settings: { menu_order: ["b", "a", "c"] },
    installed: [{ name: "a" }, { name: "b" }, { name: "c" }],
  });
  vm.runInContext(between(apps, "function inOrder(", "/* ---- sorting the installed applications ----"),
    context);
  vm.runInContext(between(apps, "/* ---- sorting the installed applications ----", "function drawTiles()"),
    context);
  const answer = url => {
    if (!answers.has(url)) answers.set(url, deferred());
    return answers.get(url);
  };
  const names = () => context.installed.map(have => have.name);
  const sorting = () => vm.runInContext("sorting", context);
  const button = () => elements.get("sort-apps");
  /* Starts a session and answers both reads as the device holds them. */
  const started = async () => {
    const starting = context.startSorting();
    answer("/api/settings").resolve({ menu_order: ["b", "a", "c"] });
    answer("/api/apps").resolve([{ name: "a" }, { name: "b" }, { name: "c" }]);
    await starting;
    answers.clear();
  };
  return { context, setAppsState: state => { appsState = state; }, answer, asked, toasts, loads, drawn: () => drawn, names, sorting, button, started };
}

/* The first press takes the tiles at once in the menu's order; the press that sends
   waits for the device's order and list, which an untouched draft then follows. */
async function testSortStartsAtOnce() {
  const page = sortingContext();
  const starting = page.context.startSorting();
  assert.equal(page.sorting(), true, "the mode starts before the device answers");
  assert.deepEqual(page.names(), ["b", "a", "c"], "the draft starts in the menu's order, not the title order");
  assert.equal(page.drawn(), 1);
  assert.equal(page.button().disabled, true, "nothing is sent before the device's list is read");
  page.answer("/api/settings").resolve({ menu_order: ["c", "b", "a"] });
  page.answer("/api/apps").resolve([{ name: "a" }, { name: "b" }, { name: "c" }]);
  await starting;
  assert.deepEqual(page.names(), ["c", "b", "a"], "an untouched draft follows the device's order");
  assert.deepEqual(page.context.settings.menu_order, ["c", "b", "a"]);
  assert.equal(page.button().disabled, false);
  assert.deepEqual(page.loads, [], "the reads leave the page's load states alone");
}

/* Without a list read there are no tiles: the press reloads the list, and nothing is taken. */
async function testSortWithoutTheList() {
  const page = sortingContext();
  page.setAppsState("failed");
  await page.context.startSorting();
  assert.equal(page.sorting(), false);
  assert.deepEqual(page.loads, [["apps", false]]);
  assert.deepEqual(page.asked, []);
  assert.equal(page.button().disabled, false);
}

/* A tile dragged before the device answers keeps its place; the device's list decides
   which applications there are, and one the draft does not name goes first. */
async function testDraggedDraftTakesTheDeviceList() {
  const page = sortingContext();
  const starting = page.context.startSorting();
  page.context.installed = [{ name: "c" }, { name: "a" }, { name: "b" }];
  page.answer("/api/settings").resolve({ menu_order: ["b", "a", "c", "d"] });
  page.answer("/api/apps").resolve([{ name: "a" }, { name: "c" }, { name: "d" }]);
  await starting;
  assert.equal(page.sorting(), true);
  assert.deepEqual(page.names(), ["d", "c", "a"]);

  /* The same applications in the same places leave a drag under way alone. */
  const again = sortingContext();
  const restarting = again.context.startSorting();
  vm.runInContext("dragStop = () => {}", again.context);
  again.answer("/api/settings").resolve({ menu_order: ["b", "a", "c"] });
  again.answer("/api/apps").resolve([{ name: "a", version: "2" }, { name: "b" }, { name: "c" }]);
  await restarting;
  assert.equal(again.drawn(), 1, "no rebuild under the drag");
  assert.equal(again.context.installed[1].version, "2", "the tiles carry the device's list");
}

/* A failed read ends the session, dragged or not: the draft cannot be sent. */
async function testFailedReadEndsTheSession() {
  for (const asleep of [false, true]) {
    const page = sortingContext();
    const starting = page.context.startSorting();
    page.context.installed = [{ name: "c" }, { name: "a" }, { name: "b" }];
    page.answer("/api/settings").reject(asleep ? Object.assign(new Error("Asleep."), { deviceAsleep: true })
      : new Error("Device unreachable."));
    page.answer("/api/apps").resolve([]);
    await starting;
    assert.equal(page.sorting(), false);
    assert.deepEqual(page.context.settings.menu_order, ["b", "a", "c"]);
    assert.deepEqual(page.toasts, asleep ? [] : ["Device unreachable."]);
    assert.equal(page.button().disabled, false);
  }
}

/* A fresh list that ends the session wins over the session's own reads. */
async function testFreshListEndsTheSession() {
  const page = sortingContext();
  const starting = page.context.startSorting();
  vm.runInContext("sorting = false", page.context);
  page.context.installed = [{ name: "a" }];
  page.answer("/api/settings").resolve({ menu_order: ["c", "b", "a"] });
  page.answer("/api/apps").resolve([{ name: "a" }, { name: "b" }]);
  await starting;
  assert.equal(page.sorting(), false);
  assert.deepEqual(page.names(), ["a"]);
  assert.deepEqual(page.context.settings.menu_order, ["b", "a", "c"]);
  assert.equal(page.button().disabled, false);
}

/* The second press shows the new order at once and sends it as one write; settings
   reloaded before the write landed do not take it back. */
async function testSaveShowsTheOrderAtOnce() {
  const page = sortingContext();
  await page.started();
  page.context.installed = [{ name: "c" }, { name: "a" }, { name: "b" }];
  const saving = page.context.applyOrder();
  assert.equal(page.sorting(), false);
  assert.deepEqual(page.context.settings.menu_order, ["c", "a", "b"]);
  assert.equal(page.button().disabled, true, "one write at a time");
  const write = page.asked.at(-1);
  assert.equal(write.url, "/api/apps/order");
  assert.deepEqual(JSON.parse(write.body).order, ["c", "a", "b"]);
  page.context.settings = { menu_order: ["b", "a", "c"] };
  page.answer("/api/apps/order").resolve({ ok: "Saved." });
  await saving;
  assert.deepEqual(page.context.settings.menu_order, ["c", "a", "b"]);
  assert.deepEqual(page.toasts, ["Saved."]);
  assert.equal(page.button().disabled, false);
}

/* A refused order puts the old one back and reloads the list; a busy or sleeping
   device keeps the draft for the next press. */
async function testRefusals() {
  const cases = [
    { error: Object.assign(new Error("Invalid order."), { status: 400 }), keeps: false, toasts: 1 },
    { error: Object.assign(new Error("Device busy."), { status: 503 }), keeps: true, toasts: 1 },
    { error: Object.assign(new Error("Asleep."), { deviceAsleep: true }), keeps: true, toasts: 0 },
  ];
  for (const { error, keeps, toasts } of cases) {
    const page = sortingContext();
    await page.started();
    page.context.installed = [{ name: "c" }, { name: "a" }, { name: "b" }];
    const saving = page.context.applyOrder();
    page.answer("/api/apps/order").reject(error);
    await saving;
    assert.deepEqual(page.context.settings.menu_order, ["b", "a", "c"], error.message);
    assert.equal(page.sorting(), keeps, error.message);
    assert.deepEqual(page.names(), ["c", "a", "b"], error.message);
    assert.deepEqual(page.loads, keeps ? [] : [["apps", false]], error.message);
    assert.equal(page.toasts.length, toasts, error.message);
    assert.equal(page.button().disabled, false);
  }
}

/* Settings and a list reloaded during the write are the device's: a refusal leaves them. */
async function testRefusalAfterReload() {
  const page = sortingContext();
  await page.started();
  page.context.installed = [{ name: "c" }, { name: "a" }, { name: "b" }];
  const saving = page.context.applyOrder();
  page.context.settings = { menu_order: ["a", "c", "b"] };
  page.context.installed = [{ name: "a" }, { name: "b" }, { name: "c" }];
  page.answer("/api/apps/order").reject(Object.assign(new Error("Device busy."), { status: 503 }));
  await saving;
  assert.deepEqual(page.context.settings.menu_order, ["a", "c", "b"]);
  assert.equal(page.sorting(), false, "no draft is left to retry");
  assert.deepEqual(page.loads, []);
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
  /* A rebuild ends a drag under way: the drag stops before the tiles change under it. */
  let stops = 0;
  context.dragStop = () => { stops++; };
  context.drawTiles();
  assert.equal(stops, 1, "the drag under way ends before the tiles change");
}

testOrderAfterDrop();
testDrawTilesFollowsTheDraft();
void (async () => {
  await testSortStartsAtOnce();
  await testSortWithoutTheList();
  await testDraggedDraftTakesTheDeviceList();
  await testFailedReadEndsTheSession();
  await testFreshListEndsTheSession();
  await testSaveShowsTheOrderAtOnce();
  await testRefusals();
  await testRefusalAfterReload();
  console.log("test_app_order: drop place, sort mode and the one write passed.");
})().catch(error => { console.error(error); process.exitCode = 1; });
