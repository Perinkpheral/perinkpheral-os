// SPDX-License-Identifier: MIT
// The place search offers a place by its name; a repeated name gets its country, and one still
// repeated its coordinates. The chosen value is the name alone.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");
const apps = fs.readFileSync(path.join(__dirname, "../../main/web/js/apps.js"), "utf8");
const between = (text, from, to) => text.slice(text.indexOf(from), text.indexOf(to, text.indexOf(from)));

function element(tag) {
  const node = {
    tag, children: [], dataset: {}, listeners: {}, className: "", value: "", textContent: "",
    classList: { toggle() {} },
    append(...nodes) { node.children.push(...nodes); },
    replaceChildren(...nodes) { node.children = nodes; },
    addEventListener(event, handler) { node.listeners[event] = handler; },
    setSelectionRange() {},
  };
  return node;
}

const place = (name, state, country, longitude, latitude) =>
  ({ properties: { name, state, country }, geometry: { coordinates: [longitude, latitude] } });
let features = [];
const context = vm.createContext({
  make: (tag, properties = {}) => Object.assign(element(tag), properties),
  setTimeout: run => { run(); return 1; }, clearTimeout() {},
  fetch: async () => ({ json: async () => ({ features }) }),
  PLACES_URL: "https://places.test/?q=", PLACES_OFFERED: 6, PLACE_TYPING_PAUSE_MS: 0,
});
vm.runInContext(between(apps, "function ascii(", "/* A place is typed") + between(apps, "function placeField(", "/* What a setting reads as"), context);

const flush = async () => { for (let step = 0; step < 10; step++) await Promise.resolve(); };
const input = element("input"), latitude = element("input"), longitude = element("input");
input.maxLength = 255;
const box = context.placeField(input, latitude, longitude);
const list = box.children[1];
const search = async (text, answer) => {
  features = answer;
  input.value = text;
  input.listeners.input();
  await flush();
  return list.children.map(row => row.textContent);
};

(async () => {
  assert.deepEqual(await search("lyo", [place("Lyon", "Auvergne-Rhone-Alpes", "France", 4.84, 45.76)]), ["Lyon"],
                   "a unique name alone");
  assert.deepEqual(await search("paris", [
    place("Paris", "Ile-de-France", "France", 2.3522, 48.8566),
    place("Paris", "Texas", "United States", -95.5555, 33.6609),
    place("Paris", "Ile-de-France", "France", 2.3522, 48.8566), /* the same place twice is offered once */
    place("Paris", "Ile-de-France", "France", 2.3533, 48.8577), /* and so is one that would read the same */
    place("Parisot", "Occitania", "France", 1.8550, 44.2650),
  ]), ["Paris, France", "Paris, United States", "Parisot"], "a repeated name gets its country, a unique one not");
  assert.deepEqual(await search("springfield", [
    place("Springfield", "Illinois", "United States", -89.6501, 39.7817),
    place("Springfield", "Missouri", "United States", -93.2923, 37.2090),
    place("Springfield", "Victoria", "Australia", 145.0, -37.0),
  ]), ["Springfield, United States (39.78, -89.65)", "Springfield, United States (37.21, -93.29)",
       "Springfield, Australia"], "the same name and country: coordinates");
  assert.deepEqual(await search("victoria", [
    place("Victoria", "British Columbia", "Canada", -123.37, 48.43),
    place("Victoria", "Lacs", "C\u00f4te d\u2019Ivoire", -4.5, 6.6),
  ]), ["Victoria, Canada", "Victoria, C\u00f4te d\u2019Ivoire"], "a country is shown as the search names it");
  await search("paris", [place("Paris", "Ile-de-France", "France", 2.3522, 48.8566),
                         place("Paris", "Texas", "United States", -95.5555, 33.6609)]);
  list.children[1].listeners.mousedown({ preventDefault() {} });
  assert.equal(input.value, "Paris", "the chosen value is the name alone");
  assert.equal(latitude.value, "33.6609");
  assert.equal(longitude.value, "-95.5555");
  console.log("place search: ok");
})().catch(error => { console.error(error); process.exit(1); });
