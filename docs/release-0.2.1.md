# 0.2.1 working list

Temporary. Delete this file before the branch is merged.

Branch `release/0.2.1` in every repository. Nothing goes to `main` until the owner
says so.

## Rules

- No ABI change: `sdk/abi/3.txt` and `sdk/abi/3/` stay byte for byte.
- No behaviour change unless an item below says so.

## Done on the branch

- Guide and manual rewritten (`docs/guide/source`, `docs/manual/source`).
- Agent documentation: `CLAUDE.md`, `AGENTS.md`, `docs/specification.md`.
- READMEs of all five repositories.
- Poller split, no behaviour change: pure `poll_cooldown`, `poll_memory`,
  `poll_transport` with host tests; `fetch_job.c`; `poller_session.c` (HTTP session,
  cut watchdog, TLS trust) and `poller_deliver.c` (answer delivery) out of
  `poller_net.c`. Function bodies compared before and after: renames and the
  extracted pure parts only.

- Install: no room to read or parse a downloaded manifest answers "Not enough
  memory." (retryable) instead of "Invalid manifest.".
- `app_manifest.c` split: parsing (784 lines), `app_manifest_settings.c`,
  `app_manifest_hosts.c`, `manifest_text.c`, the private `app_manifest_parts.h`;
  the public API is unchanged, function bodies compared before and after. The
  simulator compiles the new files: re-record the CLion plugin's simulator
  provenance before release.
- `wasm_check.c`: the module's byte checks out of `app.c`; which imports are
  offered is the caller's callback. The strings table load stays in `app.c`: it
  needs the handler budget and the runtime.
- `web_server.c` (910 lines) after the pattern `web_apps.c` and `web_screen.c`
  already had: request checks, the page and registration stay (370 lines); the
  device's routes are `web_device.c`, firmware's `web_ota.c`. The response
  helpers are `web_util.h` (`web_send_failure`, `web_send_error`, `web_send_ok`,
  `WEB_STATUS_*`); confirmation on the device is `web_server.c`'s, exported.
  The status JSON stays in its handler: a pure builder would add a struct copy
  of every field for no new test.
- Shared pieces: `unicode.c` (hex digits, surrogate pairs, UTF-8) for
  `json_tree.c` and `catalog_stream.c`; `app_copy_value` for the four calls that
  give a value whole or HOST_ERR_NO_SPACE; `app_space_kv_bytes` for the device's
  and the simulator's count of a stored value.
- Simulator requests in a route table, as `web_route_t` on the device.
- Audit of snprintf truncation and unchecked allocations in firmware and recovery:
  no other defect.
- Comments: history, narration and repetition out; the rest short, English, in the
  vocabulary of CLAUDE.md. Comment-only commits, checked token for token.
- One vocabulary in internal names (CLAUDE.md, Conventions): notify, check, record,
  remove/drop, space, valid, alloc/free; `app_room` is `app_space`. Public names
  unchanged.
- Versioning policy: CLAUDE.md "Versions", AGENTS.md "Releases", README.
- Commit hooks in all five repositories (AGENTS.md, "Commit hooks"), run by CI's Lint
  job; the trees formatted once. The catalog builds byte-identical from the
  formatted SDK and sources.
- Deadline table packed: 1,864 bytes of static RAM (decision 0007, addendum).
- The interpreter's limits in one place, `firmware/components/wasm3/m3_limits.h`, for
  the firmware, the simulator and the host tests. Before, the simulator and the host
  tests had wasm3's desktop limits (8000 slots per function, 1000 nested blocks
  against 256 and 32): a function the device refuses passed sim-test. The firmware's
  code is byte-identical; every catalog, frozen and system module compiles under the
  device limits.
- Tests: an in-memory NVS (`firmware/test/host/nvs_fake/`) with `test_settings` and
  `test_app_kv_store`; `test_glyphs` on a NOR-like flash; CI runs every page test.
- Timer 0.2.1 (one write per minute setting), the input queue at 40 places, the remove
  dialog's wording, `poller_hurry` under the lock, the wasi-sdk checksum in CI.
- Behaviour change, the owner's decision: no compatibility with pre-0.2.0 data. Gone:
  the copy of application stores from the settings partition, the repair of an
  untranslated language, the strip of the official source from a stored list.
  Author-less packages stay accepted: they are ABI 3 input.

## Looked at and left

- `sdk/check/standin.c`, `sdk/check/checks.c`, `tools/simulator/sim.c`: each is one
  state machine over shared state (`world`, `checking`, `s_wm` and the rest); split
  files would share that state through an internal header, more coupling than now.
- `web/js/apps.js`: four concerns in one file; seven browser tests read it by name;
  the gain is small.
- `app_code.c` and `glyphs.c`: they share only the opening of a mapped partition,
  eight lines with different log lines; a helper would not be shorter.
- Host and Origin checks of main and recovery: the same matching loop with
  different rules (recovery: port 80 and an exact http Origin); a shared function
  would save a few lines and blur that difference.
- `appconf_validate` repeats the ranges of the `FIELDS` table, but each check has
  its own message that reaches the page: driving it from the table changes the
  messages or adds a message column.
- `sdk/lib/json_pick.c` keeps its own UTF-8 code: it is linked into every
  application, and a change there changes every catalog package.
- `host.c`, the Settings system application, `app_kv.c`.

## Candidates

- Input queue drops during a full refresh; Timer writes on every minute step.
- Slow TLS handshake holds the poller (`poller_session.c`, CLAUDE.md "Open items").
- Cosmetic fixes collected during acceptance.

## Before merge

- Host tests, `tools/cli/gradlew -p tools/core check`, `-p tools/cli check`, web
  tests, `sim-test firmware/test/sim`, both firmware builds, `app-check` of the
  catalog.
- Rebuild the CLion plugin's bundled simulators again if the simulator's inputs change
  after 2026-11-29 (perinkpheral-clion-plugin README, "Bundled simulators").
- Run `pre-commit run --all-files` in every repository once more.
- Delete this file.
