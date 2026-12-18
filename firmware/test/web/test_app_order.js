// SPDX-License-Identifier: MIT
// Sorting the installed applications: where a dragged tile lands, the sort mode
// taking the tiles as they stand, and the one write that sends the order.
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

/* The sort mode: one press reads the order anew and takes the tiles, a second
   sends them as one write; the device's answers decide what happens next. */
async function testSortMode() {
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
  const asked = [], toasts = [], drawn = [];
  let readingFails = false;
  const context = vm.createContext({
    byId, pixels: () => ({}), t: text => text, translated: text => text,
    toast: text => toasts.push(text),
    ask: async (url, options) => {
      asked.push({ url, body: options.body });
      if (asked.length === 2) throw Object.assign(new Error("Invalid order."), { status: 400 });
      if (asked.length === 3) throw Object.assign(new Error("Device busy."), { status: 503 });
      if (asked.length === 4) throw Object.assign(new Error("Asleep."), { deviceAsleep: true });
      return { ok: "Saved." };
    },
    post: body => ({ method: "POST", body: JSON.stringify(body) }),
    loadSettings: async () => {
      if (readingFails) throw new Error("Device unreachable.");
      drawn.push("settings");
    },
    loadApps: async () => { drawn.push("apps"); },
    drawTiles: () => { drawn.push("tiles"); },
    settings: { menu_order: ["b", "a", "c"] },
    installed: [{ name: "a" }, { name: "b" }, { name: "c" }],
  });
  vm.runInContext(between(apps, "function inMenuOrder(", "/* ---- sorting the installed applications ----"),
    context);
  vm.runInContext(between(apps, "/* ---- sorting the installed applications ----", "function drawTiles()"),
    context);
  const click = async () => {
    await elements.get("sort-apps").listeners.click();
    await new Promise(resolve => setImmediate(resolve));
  };

  /* A failed reading takes nothing: the mode does not start. */
  readingFails = true;
  await click();
  assert.deepEqual(drawn, []);
  assert.deepEqual(toasts, ["Device unreachable."]);
  readingFails = false;

  /* First press: the order is read anew, then the tiles are taken. */
  await click();
  assert.deepEqual(drawn, ["settings", "apps", "tiles"]);
  assert.equal(asked.length, 0);
  assert.deepEqual(context.installed.map(have => have.name), ["b", "a", "c"],
    "the draft starts in the device's menu order, not the title order");

  /* The write carries the order the tiles stand in, and the page follows it. */
  context.installed = [{ name: "c" }, { name: "a" }, { name: "b" }];
  await click();
  assert.equal(asked.length, 1);
  assert.equal(asked[0].url, "/api/apps/order");
  assert.deepEqual(JSON.parse(asked[0].body).order, ["c", "a", "b"]);
  assert.deepEqual(context.settings.menu_order, ["c", "a", "b"]);
  assert.deepEqual(toasts, ["Device unreachable.", "Saved."]);

  /* The device refuses the order: read anew, and the mode ends. */
  await click();
  await click();
  assert.equal(asked.length, 2);
  assert.deepEqual(drawn.slice(-2), ["apps", "tiles"]);
  assert.deepEqual(toasts.at(-1), "Invalid order.");

  /* A busy device keeps the mode and the draft: the next press applies again. */
  await click();
  const beforeBusy = drawn.length;
  await click();
  assert.equal(asked.length, 3);
  assert.deepEqual(toasts.at(-1), "Device busy.");
  assert.deepEqual(drawn.slice(beforeBusy), ["tiles"], "a busy device reads nothing anew");

  /* A sleeping device is no message of its own, and the mode stays. */
  await click();
  assert.equal(asked.length, 4);
  assert.equal(toasts.length, 4, "the asleep error adds no message");
  assert.equal(elements.get("sort-apps").disabled, false);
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
void testSortMode().then(() => console.log("test_app_order: drop place, sort mode and the one write passed."));
