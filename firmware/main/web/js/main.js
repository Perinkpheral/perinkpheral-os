/* SPDX-License-Identifier: MIT
 * The start: everything the device reports, read once and again after a restart. */
"use strict";

/* A device on its setup access point is not online: the catalogs it would fetch for the
 * page wait for a network, and the page opens at the network settings. */
const isOffline = () => status.wifi === "setup" || status.wifi === "rescue";

/* A catalog or glyph refresh already in flight is adopted, with a deadline for its current
 * request and each that follows. Successful reads share one retry record. */
function startPageReload() {
  const reads = typeof catalogReads !== "undefined" && catalogReads && !catalogReads.cancelled
    ? catalogReads : typeof glyphReads !== "undefined" && glyphReads && !glyphReads.cancelled
    ? glyphReads : readCycle();
  reads.bound();
  return reads;
}

async function loadAll(reads = startPageReload(), waitForCatalog = false) {
  try {
    const results = await Promise.allSettled([
      reads.read("status", loadStatus), reads.read("settings", loadSettings),
      reads.read("apps", options => loadApps(false, options)),
    ]);
    if (reads.cancelled) return;
    const failed = results.find(answer => answer.status === "rejected");
    if (failed) throw failed.reason;
  } catch (error) {
    wantGlyphs();
    /* The catalog is not requested then, and must not go on saying it is loading. */
    if (!catalogsRead) loadState.catalog = "failed";
    if (stateOf("sources") !== "ready") sayState(byId("source-rows"), "failed", loadSources);
    drawTiles();
    throw error;
  }
  if (!catalogsRead) delete loadState.catalog;
  /* Glyph failures are retried with the same wake cycle, independently of the catalog. */
  const glyphs = Promise.resolve(waitForCatalog ? wantGlyphs(true, reads) : wantGlyphs())
    .then(() => true, () => false);
  wantScan();
  /* Control is for firmware with the development tools: the status says so. */
  byId("nav-control").hidden = !status.dev_tools;
  if (!status.dev_tools && currentSection() === "control") location.hash = "#device";
  if (isOffline()) {
    await reads.read("sources", options => loadSources(!waitForCatalog, options));
    /* the catalog is on the internet */
    loadState.catalog = "offline";
    drawTiles();
    if (!location.hash) location.hash = "#settings:network";
    return glyphs;
  }
  if (waitForCatalog) {
    const catalog = await loadCatalogs(false, reads);
    return await glyphs && catalog !== false;
  }
  loadCatalogs().catch(() => {});
}

window.addEventListener("hashchange", showSection);
showPane("general");
showSection();
/* What the browser kept of the catalog is shown before the device is asked anything. */
try {
  showKeptCatalog();
  drawTiles();
} catch (error) {
  /* What was kept cannot be drawn: it is dropped, and the page starts as it does without it. */
  forgetKeptCatalog();
  drawTiles();
}
/* Escape abandons an action waiting for wake; the sleep screen stays until an answer. */
byId("asleep").addEventListener("cancel", event => {
  event.preventDefault();
  if (pendingAction) pendingAction.cancel();
});
document.addEventListener("visibilitychange", () => {
  stopReachability();
  if (!document.hidden) {
    /* USB may have disconnected while the tab was hidden; only a new status can rule out sleep. */
    delete status.usb_host;
    checkReachability();
  }
});
/* Initial connection retries keep any device reads that already succeeded. */
const startupReads = readCycle();
changingConnection(() => loadAll(startupReads)).then(scheduleReachability)
  .catch(() => afterRestart("Connecting", 2000, startupReads));
