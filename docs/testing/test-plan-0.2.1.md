# Test plan 0.2.1: host tests for the uncovered firmware

For one coding agent working alone. The result is new host tests in
`firmware/test/host/` and one report, `docs/testing/test-report-0.2.1.md`. A reviewer
accepts or rejects each test; nothing here changes the firmware.

## Rules

- Work on branch `release/0.2.1`, the only branch besides `main`. Never create a branch
  or a worktree, never switch to another branch, never touch `main`. Commit each target
  separately: the test, its stubs, its Makefile lines. Commit message: what the test
  covers, in one paragraph. Before each push run `git pull --rebase origin
  release/0.2.1` (others commit to the same branch), then `git push origin
  release/0.2.1`. Without push access, leave the commits and at the end make
  `git bundle create tests-0.2.1.bundle origin/release/0.2.1..release/0.2.1`.
- Change only `firmware/test/host/` (new files, the Makefile, new stub folders) and the
  report. Never edit product code: `firmware/main`, `firmware/components`,
  `firmware/system`, `recovery`, `sdk`, `tools`.
- A test that fails because the firmware does not do what `docs/specification.md`, the
  header comments or the guide say is a finding. Do not fix the firmware and do not
  weaken the test to make it pass. Keep the failing check out of the build (in the
  report, as code), and report it.
- Do not contact any device or network service. Everything runs on this computer.
- Read `CLAUDE.md` first, then `AGENTS.md` ("Tests", "Commit hooks"). Code style is
  enforced by the commit hooks: run `pre-commit install` once; if a commit is refused,
  read why, fix, commit again.

## How tests here are built

- `tinytest.h`: `CHECK(cond)`, `CHECK_STR(a, b)`, `REPORT()` at the end of `main`.
- A test includes the C file under test (`#include "../../main/<file>.c"`) to reach its
  static functions, or links it. Stubs for ESP-IDF headers live in `*_stubs/` folders;
  each test chooses its folders with `-I` in its Makefile rule.
- `nvs_fake/`: ESP-IDF's NVS in memory, with injected faults (`nvs_fake.h`). Use it for
  anything that stores. Examples: `test_settings.c`, `test_app_kv_store.c`.
- `test_glyphs.c`: a flash partition in memory that behaves as NOR flash.
- Register a test in the Makefile: `TESTS += test_<name>`, and a rule that names every
  source and header it depends on. Build flags are `-Wall -Wextra -Werror` with address
  and undefined-behaviour sanitizers: a test must be clean under them.
- Run one test: `make -C firmware/test/host test_<name> && firmware/test/host/test_<name>`.
  Run all: `make -C firmware/test/host test` (needs `WASI_SDK_PATH` and Java 21: the
  suite builds wasm fixtures and runs `tools/perinkpheral` checks).

## What a good test is

- It checks behaviour a user or another module depends on, as the specification states
  it: what is stored, what is refused, what survives a restart, what a failure leaves.
  Not the order of internal calls.
- Every check has a reason a reader can see: a one-line comment above a group of
  checks says what it proves.
- Deterministic: no sleeps, no wall clock, no randomness, no files outside a temporary
  folder the test makes and removes.
- Fakes record what the code under test did (writes, calls, arguments) so the test can
  check effects. Fakes stay small and are shared when two tests need the same one.

## Review of every test

A test is committed only after its own review, and accepted only after the reviewer's.

### Before the commit: the author's review

Go through the test against this list and fix what fails:

- Each check would fail if the behaviour it names broke. A check that passes whatever
  the code does (it compares a value with itself, reads back what the test just wrote
  without the code under test in between, or only checks that nothing crashed) is
  deleted or rewritten.
- The expected values come from the specification, a header comment, the guide or the
  API description, never from running the code and copying its output. Name the place
  in the comment above the checks.
- Every branch of the target the list names is reached: success, each refusal, each
  failure of a fake, the limits and one past them.
- Fakes do no more than the real thing: a fake that accepts what ESP-IDF would refuse,
  or succeeds where the real call can fail, hides defects. Each fake can be made to
  fail, and the test makes it fail.
- The test leaves no state behind: files, folders, globals and fakes are reset between
  cases, so the cases pass in any order.

Then prove the test with mutations. In a scratch copy of the repository (never in the
working checkout), make three small faults in the file under test, one at a time: invert
a condition, drop a store or a check, return early with success. Build and run the test
against each. Each mutation must make at least one check fail. A mutation that survives
is a gap: add the check that catches it and repeat. Record the three mutations and the
check that caught each in the report.

### After the commit: the reviewer's acceptance

The reviewer reads every test and accepts it, sends it back or rejects it. Sent back
or rejected:

- a check without a documented expectation, or one that restates the implementation;
- a mutation that survives the reviewer's own attempt;
- a test that changes or depends on product code;
- a test that is slow (over a second), flaky or depends on the machine;
- a finding that is not a difference between the documentation and the firmware.

A rejected test is reverted in `release/0.2.1`; the report records each decision.

## Targets, in order

Each target lists what to cover. Read the file and its callers before writing; the list
is the minimum.

### 1. `firmware/main/host_apps.c`: the installed applications on the main event loop

- `host_reload_apps()`: scenes of removed applications are dropped and nobody keeps a
  pointer to them; alarms of removed applications are cancelled
  (`remove_orphan_alarms`); the header state of removed applications is cleared.
- `notify_new_versions()`: an application that has not run before receives
  `APP_DELIVERY_INSTALLED`, a changed version `APP_DELIVERY_UPDATED`, an unchanged one
  nothing; the run id is recorded only after the delivery
  (`app_kv_run_id`/`app_kv_set_run_id`).
- `host_notify_intent()`: only applications that subscribed to the intent are loaded
  and receive it.
- `host_deliver()`: to the scene on the screen directly; to an application off the
  screen through background delivery; refused while another delivery runs.
- `host_ring_alarm()`, `host_remove_app_later()`, `host_reload_apps_later()` and
  `host_apps_after_event()`: deferred work runs after the handler, once.

### 2. `firmware/main/app_update.c`: automatic application updates

- `app_update_is_due()`: does nothing while automatic updates are off
  (`app_auto_update`), runs once when due, schedules the next pass
  (`app_update_schedule`).
- `check_catalogs()`/`update_one()`: only an installed application with a newer
  version is updated (`app_update_policy`); an entry that needs newer firmware or
  another ABI is skipped; an entry whose author is not allowed for its source is
  skipped; a retryable failure ("Not enough memory.", "Device busy.", network) is
  retried at most `UPDATE_RETRIES` times; a final failure leaves the installed version.
- Fake the catalog stream (`catalog_stream.h`) and the installer (`app_install.h`);
  record which applications were installed with which files.

### 3. `firmware/main/power.c`: power profiles

- `power_start()`/`power_set_mode()`: plugged, saving and automatic modes as the
  specification ("Power") describes; `power_is_saving()` follows the mode and the
  cable (`power_check()`).
- `power_record_press()` opens the awake period; `power_awake_period_ended()` closes it;
  the reachable callback (`power_on_reachable`) is called on every change and only on a
  change.
- `power_hold_radio()`/`power_release_radio()`: holds nest; the radio sleeps again only
  after the last release.
- Stub the USB-JTAG, `esp_pm`, `periph_ctrl`, `wifi` and `deadlines` headers in a new
  `power_stubs/` folder; record what the stubs were asked.

### 4. `firmware/main/web_device.c` and `firmware/main/web_apps.c`: request handling

- Use the route harness of `test_web_memory.c` (`httpd_req_t` stubs, recorded
  responses). For every route of `WEB_DEVICE_ROUTES` and the application routes: a
  valid request gets the status and body `docs/api/openapi.yaml` promises; a malformed
  JSON body, a missing field, a value of the wrong type, a body over its limit and an
  unknown application name are refused with the documented status and change nothing
  (check the store and the settings through their fakes).
- Settings saves go through `settings_change()`: an invalid value answers
  "Invalid value." and stores nothing.

### 5. If time remains

- `firmware/main/timers.c`, `reset.c`, `crash_note.c`, `web_util.c` (`receive_body`).
- `recovery/main/main.c`: the three routes recovery serves (`/`, `GET /api/status`,
  `POST /api/ota`) and the upload checks.

## Measuring

Measure line coverage before the first target and after the last, with the same
command, and put both in the report:

The C compiler must be clang. On macOS the LLVM tools are `xcrun llvm-profdata` and
`xcrun llvm-cov`; elsewhere `llvm-profdata` and `llvm-cov` of the same version as clang
(set `LLVM` below accordingly).

```sh
LLVM="xcrun "   # macOS; on Linux: LLVM=""
C=$(mktemp -d); git clone -q --branch release/0.2.1 . "$C"; cd "$C/firmware/test/host"
export LLVM_PROFILE_FILE="$C/prof/%p-%m.profraw"
CC=clang CFLAGS="-std=c11 -Wall -Wextra -Werror -g -O0 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 \
  -fprofile-instr-generate -fcoverage-mapping" make test -j8
${LLVM}llvm-profdata merge -sparse "$C"/prof/*.profraw -o "$C/all.profdata"
set -- $(for f in test_*; do [ -f "$f" ] && [ -x "$f" ] && echo "$f"; done)
first=$1; shift; objects=""; for b in "$@"; do objects="$objects -object $b"; done
${LLVM}llvm-cov report $first $objects -instr-profile="$C/all.profdata" | grep -E 'main/|TOTAL'
```

On 2026-11-29, before this plan: 80.66 % of lines; `host_apps.c` 8 %, `web_apps.c` 11 %,
`web_device.c` 19 %; `app_update.c` and `power.c` compiled by no test.

## The report

`docs/testing/test-report-0.2.1.md`, committed last on the branch:

```
# Test report 0.2.1

Coverage before: <TOTAL line %>, after: <TOTAL line %>.

## <target number>. <file>
Tests: <test files>, <number of checks>, all passing.
Covered: <what the tests prove, one line each>.
Mutations: <fault> - caught by <check>; one line each, three at least.
Not covered: <what was left and why>.
Coverage: <file line % before> -> <after>.

### Finding <target>.<n>: <one-line title>
File: <path>:<line>
Expected: <what the specification, header or guide says, with its place>
Actual: <what the firmware does>
Test: <the failing check, as code>
```

A finding is only a difference between documented and actual behaviour, shown by a
failing check. No style remarks, no refactoring proposals.
