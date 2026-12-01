// SPDX-License-Identifier: MIT
// An application's settings form: a value saved empty opens empty, a setting with nothing stored shows its default.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");
const read = name => fs.readFileSync(path.join(__dirname, "../../main/web/js", name), "utf8");
const core = read("core.js"), apps = read("apps.js");
const between = (text, from, to) => text.slice(text.indexOf(from), text.indexOf(to, text.indexOf(from)));

/* An element as far as the form's code asks of one. */
function element(tag) {
  const node = {
    tag, children: [], dataset: {}, listeners: {}, className: "", value: "",
    append(...nodes) { node.children.push(...nodes.filter(child => typeof child !== "string")); },
    prepend(...nodes) { node.children.unshift(...nodes.filter(child => typeof child !== "string")); },
    replaceChildren(...nodes) { node.children = nodes; },
    addEventListener(event, handler) { node.listeners[event] = handler; },
    attributes: {}, setAttribute(name, value) { node.attributes[name] = value; },
    querySelectorAll(selector) {
      const found = [], wanted = selector.split(",").map(part => part.trim());
      const matches = child => wanted.some(part => part.startsWith(".")
        ? child.className.split(" ").includes(part.slice(1)) : child.tag === part);
      const walk = parent => parent.children.forEach(child => { if (matches(child)) found.push(child); walk(child); });
      walk(node);
      return found;
    },
  };
  return node;
}

const context = vm.createContext({
  document: { createElement: tag => element(tag) }, MANIFEST_SETTING_VALUE_MAX: 255, MANIFEST_LIST_ITEM_MAX: 63,
});
vm.runInContext(core.slice(0, core.indexOf("const CONFIRM_ON_DEVICE")), context);
vm.runInContext(between(core, "function editableList(", "\n}\n") + "\n}\n", context);
vm.runInContext(between(apps, "function placeField(", "let appInDialog"), context);

const app = {
  settings: [
    { key: "city", type: "text", default: "Paris" },
    { key: "units", type: "choice", options: ["metric", "imperial"], default: "metric" },
    { key: "feeds", type: "list", default: ["one", "two"] },
    { key: "server", type: "url", default: "http://192.168.1.10:8123" },
    { key: "label", type: "text", default: "Home" },
    { key: "tags", type: "list", default: ["a", "b"] },
  ],
  /* What GET /api/apps gives: the first three saved empty, the rest never saved. */
  values: { city: "", units: "", feeds: "" },
};
const field = key => context.settingField(app, app.settings.find(setting => setting.key === key))[1];
const items = box => [...box.values()]; /* an array of this realm, to compare */

assert.equal(field("city").value, "", "a text saved empty stays empty");
assert.equal(field("units").value, "", "a choice saved empty is no choice");
assert.deepEqual(items(field("feeds")), [], "a list saved empty has no items");
assert.equal(field("server").value, "http://192.168.1.10:8123", "nothing stored: the default");
assert.equal(field("label").value, "Home");
assert.deepEqual(items(field("tags")), ["a", "b"]);

/* A help line is a part of its own under the field, for every type; no help, no line. */
const hintOf = setting => context.settingField(app, setting).filter(part => part.className === "hint");
for (const type of ["text", "secret", "link", "toggle", "choice", "list"]) {
  const setting = { key: "k", type, help: "Example: 42", ...(type === "choice" ? { options: ["a"] } : {}) };
  const hints = hintOf(setting);
  assert.equal(hints.length, 1, type + ": one help line");
  assert.equal(hints[0].tag, "small");
  assert.equal(hints[0].textContent, "Example: 42");
  const control = context.settingField(app, setting).find(part => part.dataset?.key === "k")
    || context.settingField(app, setting)[0].children.find(part => part.dataset?.key === "k");
  assert.equal(control.attributes["aria-describedby"], hints[0].id, type + ": the field names its help");
}
assert.equal(hintOf({ key: "k", type: "text" }).length, 0, "no help, no line");

/* A value stored is shown as it is. */
app.values.label = "Office";
assert.equal(field("label").value, "Office");

/* A setting named as an object's own property is still a setting. */
const odd = { settings: [{ key: "constructor", type: "text", default: "Set" }], values: {} };
assert.equal(context.settingField(odd, odd.settings[0])[1].value, "Set");
app.settings.find(setting => setting.key === "label").unavailable = true;
const unavailable = field("label");
assert.equal(unavailable.disabled, true);
assert.equal(unavailable.placeholder, "Unavailable");
assert.equal(unavailable.dataset.key, undefined, "an unavailable field cannot be submitted or filled by a companion");
assert.equal(unavailable.value, "", "an unavailable field does not display a fabricated default");
/* Exercise the actual ready-message handler, including defaults and redacted fields. */
const companionButton = element("button"), dialog = { open: true };
const messages = [], listeners = {};
const companionWindow = { postMessage: (message, origin) => messages.push({ message, origin }) };
context.companionApp = {
  name: "example", title: "Example", companion: "https://example.test/setup",
  settings: [
    { key: "absent", type: "text", default: "Default" },
    { key: "empty", type: "text", default: "Overridden" },
    { key: "list", type: "list", default: ["one", "two"] },
    { key: "empty_list", type: "list", default: ["default"] },
    { key: "missing", type: "text" },
    { key: "secret", type: "secret", default: "secret" },
    { key: "link", type: "link", default: "https://private.test/feed" },
  ],
  values: { empty: "", empty_list: "", secret: "stored secret", link: "stored link" },
};
context.URL = URL;
context.document.getElementById = id => id === "app-companion" ? companionButton : dialog;
context.window = {
  open: () => companionWindow,
  addEventListener: (event, handler) => { listeners[event] = handler; },
};
vm.runInContext("let appInDialog = companionApp;\n" +
  between(apps, "let companion = null;", "/* One page sends one install"), context);
companionButton.listeners.click();
listeners.message({ data: { perinkpheral: "ready" }, source: companionWindow, origin: "https://example.test" });
assert.equal(messages.length, 1);
assert.equal(messages[0].origin, "https://example.test");
assert.deepEqual(JSON.parse(JSON.stringify(messages[0].message.values)), {
  absent: "Default", empty: "", list: "one\ntwo", empty_list: "", missing: "",
});
console.log("app settings: ok");
