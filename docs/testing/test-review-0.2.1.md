# Test review 0.2.1

The reviewer's acceptance of the host tests written under `test-plan-0.2.1.md`, one
section per test file. Verdicts: accept, send back, reject. A test sent back is reworked
in `release/0.2.1` by its author and reviewed again from the start. The mutations are the
reviewer's own, made one at a time in a scratch copy; SURVIVED means no check failed.

## Round 1: targets 1-3 (commits f93fa0e9, 8207ffbb, 9fca0f86)

Decision: rejected and removed from `release/0.2.1`. The three targets are written again
from the plan by another agent and reviewed from the start; the findings below stay as
the review of the removed tests.

All three tests build, pass, run under one second and are stable in any order; none
changes product code. All three were sent back: each lets at least two mutations survive
and has checks whose expectations restate the implementation instead of a documented
source.

### test_host_apps.c: send back

93 checks passed in all three shuffled-order runs: 0.239-0.736 seconds. No product-code changes or test-only hooks.

Required changes:

- Fix `test_host_apps.c:902`: keeping the first installed entry retains `alpha`; the case claims to remove it. Remove the actual mid-answer recipient. Make the launcher fake at line 323 invalidate and recreate scenes, as `launcher.h:29` requires, so stale pointers cannot remain usable.
- Record recurring-alarm owner IDs at `test_host_apps.c:576`, and check them. Counts alone miss incorrect cancellation. Observe scene closure inside the removal fake to prove it precedes file removal (`host.h:86`).
- Add failed run-ID reads, notification load failure, recovery after failed marker writes, and repeated reloads proving notification consumption. At `test_host_apps.c:767`, correct "recorded only after the delivery": `sdk/host/app.h:49` requires consumption after loading and before the callback. Check that timing inside the fakes.
- Add two subscribers to one intent and record which applications are loaded. Add the plan-required active-delivery scenario; line 847 checks only the idle state. The promised refusal during another delivery is not established by `host.h:82`, so resolve that expectation without declaring an undocumented firmware defect.
- Fix reset isolation: `test_host_apps.c:654` declares `s_world_ready`, but never sets it; cleanup never runs. Exercise the 24-application capacity. Cite authoritative expectations for every check group and remove unsupported ordering claims: lines 814 and 926 check totals, not the order their comments claim.

| Mutation in `host_apps.c` | Result |
|---|---|
| Give recurring-alarm cleanup zero IDs with the correct count | **SURVIVED** |
| Deliver alarm number zero instead of the due number | Caught: `test_host_apps.c:933` |
| Persist package ID XOR 1 | Caught: `test_host_apps.c:776`, `787`, `823` |
| Remove files before closing the scene | **SURVIVED** |
| Deliver every subscribed intent to the first subscriber | **SURVIVED** |
| Replace every intent payload with `HOST_INTENT_STARTED` | Caught: `test_host_apps.c:809` |

### test_app_update.c: send back

61 checks passed in all three shuffled-order runs: 0.247-0.336 seconds. No product-code changes or test-only hooks.

Required changes:

- Replace real `time()` with a controlled clock. `test_app_update.c:432` and the firmware read it separately. Advancing the controlled clock one second between those reads produced a failure at line 435 without changing product behavior. Add unknown-clock and rollback cases.
- Replace the impossible successful fixture at `test_app_update.c:238`: it marks a one-file package valid. `docs/specification.md:366` requires 2-8 unique files, module first and manifest last; both real parser and installer reject this fixture. Validate installer inputs and compare parsed file fields instead of serialized JSON key order at line 525.
- Record and assert `options->installed_id` in `test_app_update.c:296`. `app_install.h:11` requires the exact selected installed ID. Give the installer fake persistent installed state, changed only on success; the "final failure leaves the installed version" claim at line 594 currently checks only attempt counts.
- Add failures for stream initialization, feed and finish, allocation, and deadline scheduling. The stream fakes at lines 205-246 always succeed. Record and enforce the fetch-size limit; test retryable catalog fetch failures through exhaustion and recovery. Record retry durations and check the documented 2/4/8-second delays (`docs/specification.md:77`).
- Add firmware equality, one-past and malformed-version cases; older application versions; installed/file/catalog capacity boundaries; disabling during an actual delay; becoming online during the wait; and enabling while a worker runs. The current "during a pause" case disables updates inside the installer instead.
- Replace implementation-only expectations at `test_app_update.c:488`, line 503 and line 667, or supply an existing authoritative source: the exact one-minute worker retry, 60 delay calls, and stop-on-unavailable-source policy are not specified by the permitted documentation.

| Mutation in `app_update.c` | Result |
|---|---|
| Set automatic-install `installed_id` to zero | **SURVIVED** |
| Swap SHA-256 hexadecimal nibbles | Caught: `test_app_update.c:527` |
| Double the catalog fetch-size limit | **SURVIVED** |
| Compare required firmware against the installed app's version | **SURVIVED** |
| Retry after 1/2/4 milliseconds instead of 2/4/8 seconds | **SURVIVED** |
| Classify every catalog fetch failure as HTTP 404 | **SURVIVED** |
| Pass source index zero to every installation | Caught: `test_app_update.c:654` |

### test_power.c: send back

81 checks passed in all three shuffled-order runs: 0.218-0.374 seconds. No product-code changes or test-only hooks.

Required changes:

- Replace the mutex fake at `test_power.c:179` with handle and ownership tracking. It always returns failure from `xSemaphoreTake`, then accepts `Give` anyway. Reject invalid handles, recursive acquisition and unmatched releases; exercise mutex-creation failure.
- Validate PM arguments and handles at `test_power.c:80`. The fakes accept invalid frequency ranges and lock types. Lock creation returns `ESP_OK` even when its failure flag selects a null handle; that flag is never exercised. Return realistic errors and test supported failure paths. Add deadline failure injection at line 142.
- Add an awake-period expiration while nested radio holds remain: the radio must stay on while person reachability becomes false (`power.h:22`, `power.h:57`). Check callbacks across effective mode changes after the previous awake period has ended, and start without a callback.
- At `test_power.c:300`, record delay duration and inspect the actual detach/reattach operation. Lines 306-309 inspect only startup writes. Add the connected-computer path, which must preserve the console.
- Remove implementation-restating call-count expectations such as `test_power.c:290`, lines 373 and 381. Assert radio state and documented callback transitions instead. Cite the documentation for each check group; exact register-write order is not specified by "Power and profiles."

| Mutation in `power.c` | Result |
|---|---|
| Request PM lock type 999 | **SURVIVED** |
| Configure maximum CPU frequency below minimum | **SURVIVED** |
| Count a background radio hold as person reachability | **SURVIVED** |
| Keep D+ attached during the supposed USB detach | **SURVIVED** |
| Acquire two radio holds but release one | Caught: `test_power.c:377`, `381`, `385` |
| Check the cable every second instead of every five seconds | Caught: `test_power.c:320`, `350`, `429` |

## Round 2: targets 1-5 written again (Sol and Astra)

Targets 1-3 were written by one agent and targets 4-5 by another; each agent's tests were
accepted by the other in five rounds with fresh reviewers and a growing list of mutations
(`mutations` of every round, applied one at a time). The rounds stopped on the owner's
decision once the surviving mutations were artificial (narrowed integer widths, truncated
names, one-bit identities) rather than behaviour a user or an application would meet.

Kept: `test_host_apps.c`, `test_app_update.c`, `test_power.c`, `test_web_requests.c`,
`test_timers_reset.c`, `test_service_fakes.c`. Not kept: `test_crash_note.c`,
`test_web_body.c` and `test_recovery_routes.c`, left failing by an interrupted rework.
