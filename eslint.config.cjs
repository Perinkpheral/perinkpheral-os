// SPDX-License-Identifier: MIT
"use strict";
const fs = require("node:fs");
const path = require("node:path");
const js = require("@eslint/js");
const globals = require("globals");

// The device page is classic scripts that share one global scope (page.html loads them in
// order): every top-level declaration of one file is a global of the others, and page.html
// adds the values it inlines at build time ("data:" and "defines:" lines).
const PAGE = "firmware/main/web/js";
const espree = require(require.resolve("espree", { paths: [require.resolve("eslint")] }));
const pageGlobals = {};
for (const name of fs.readdirSync(PAGE).filter(file => file.endsWith(".js"))) {
    const program = espree.parse(fs.readFileSync(path.join(PAGE, name), "utf8"), { ecmaVersion: 2022 });
    for (const node of program.body) {
        if (node.type === "VariableDeclaration") {
            for (const declaration of node.declarations) {
                pageGlobals[declaration.id.name] = node.kind === "const" ? "readonly" : "writable";
            }
        } else if (node.id) {
            pageGlobals[node.id.name] = "readonly";
        }
    }
}
const page = fs.readFileSync("firmware/main/web/page.html", "utf8");
for (const line of page.matchAll(/<!-- (?:data|defines): (.*?) -->/g)) {
    for (const word of line[1].split(/\s+/).filter(word => /^[A-Z][A-Z0-9_]*$/.test(word))) {
        pageGlobals[word] = "readonly";
    }
}

const strict = {
    "eqeqeq": ["error", "always"],
    "no-var": "error",
    "prefer-const": ["error", { ignoreReadBeforeAssign: true }],
    "no-shadow": "error",
    "no-implicit-globals": "off",
    "no-unused-vars": ["error", { vars: "local", args: "after-used", caughtErrors: "none" }],
    "no-use-before-define": ["error", { functions: false, classes: true, variables: false }],
    "curly": ["error", "multi-line"],
    "no-eval": "error",
    "no-implied-eval": "error",
    "no-new-func": "error",
    "no-throw-literal": "error",
    "no-return-assign": "error",
    "no-self-compare": "error",
    "no-unmodified-loop-condition": "error",
    "no-unreachable-loop": "error",
    "no-constant-binary-expression": "error",
    "array-callback-return": "error",

    "default-case-last": "error",
    "radix": "error",
};

module.exports = [
    js.configs.recommended,
    {
        files: [`${PAGE}/*.js`],
        languageOptions: {
            ecmaVersion: 2022,
            sourceType: "script",
            globals: { ...globals.browser, ...pageGlobals },
        },
        rules: { ...strict, "no-redeclare": "off" },
    },
    {
        files: ["firmware/test/**/*.js", "docs/**/*.cjs"],
        languageOptions: { ecmaVersion: 2022, sourceType: "commonjs", globals: { ...globals.node } },
        rules: strict,
    },
];
