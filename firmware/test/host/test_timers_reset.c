// SPDX-License-Identifier: MIT
#include <assert.h>
#include <limits.h>
#include <setjmp.h>
#include "tinytest.h"
#include "deadlines.h"
#include "nvs_fake.h"

/* Reuse the persistent NVS model; add the erase fault and open-handle guard
 * missing from that model. Only reset.c calls this adapter. */
#define nvs_flash_erase store_erase
#include "nvs_fake/nvs_fake.c"
#undef nvs_flash_erase
esp_err_t nvs_flash_erase(void);
#include "../../main/reset.c"
#include "../../main/timers.c"
#include "rtc_fixture.h"

static void restart(void)
{
    rtc_fixture_restart(&s_fr_magic, sizeof s_fr_magic);
    rtc_fixture_restart(&s_fr_check, sizeof s_fr_check);
    reset_early_init();
}

static deadline_table_t table;
static int64_t          clock_ms;
static bool             reject_deadline, reject_erase, reject_app_erase, expecting_fatal;
static jmp_buf          fatal;
static bool             erase_failed, app_erase_failed, fatal_observed;

void test_error_check(esp_err_t result)
{
    if (result != ESP_OK) {
        assert(expecting_fatal);
        fatal_observed = true;
        longjmp(fatal, 1);
    }
}

bool deadlines_set_in(deadline_kind_t kind, uint32_t owner, int number, int64_t delay)
{
    if (reject_deadline || kind < 0 || kind >= DEADLINE_KINDS || delay < 0) {
        return false;
    }
    return deadline_table_set(&table, (deadline_id_t){ kind, owner, number }, clock_ms + delay, true);
}

void deadlines_cancel(deadline_kind_t kind, uint32_t owner, int number)
{
    deadline_table_cancel(&table, (deadline_id_t){ kind, owner, number });
}

esp_err_t nvs_flash_erase(void)
{
    assert(nvs_fake_open_handles() == 0);
    erase_failed = reject_erase;
    return reject_erase ? ESP_FAIL : store_erase();
}

void app_kv_erase_all(void)
{
    assert(nvs_fake_open_handles() == 0);
    /* app_kv.c ignores the partition erase result; a failed erase keeps data. */
    app_erase_failed = reject_app_erase;
    if (!reject_app_erase) {
        (void)nvs_flash_erase_partition("appkv");
    }
}

static void reset_case(void)
{
    deadline_table_init(&table);
    clock_ms = 123456;
    reject_deadline = reject_erase = reject_app_erase = expecting_fatal = false;
    erase_failed = app_erase_failed = fatal_observed = false;
    s_fr_magic = s_fr_check = 0;
    nvs_fake_reset();
    nvs_fake_put_u8("nvs", "cfg", "language", 1);
    nvs_fake_put_u8("appkv", "a.clock", "count", 9);
    nvs_fake_put_u8("other", "sentinel", "keep", 7);
}

static void timers(void)
{
    reset_case();
    /* timers.h: scene-chosen IDs, one-shot, start/restart and zero cancels.
     * deadlines.h: relative milliseconds. Check identity and delivery, not calls. */
    for (int id = 0; id < TIMERS_COUNT; id++) {
        timers_set(id, id + 1);
    }
    deadline_id_t due = { .kind = -1, .number = -1 };
    CHECK(!deadline_table_take_due(&table, clock_ms, &due));
    for (int id = 0; id < TIMERS_COUNT; id++) {
        CHECK(deadline_table_take_due(&table, clock_ms + id + 1, &due));
        CHECK(due.kind == DEADLINE_SCENE_TIMER && due.owner == 0 && due.number == id);
        CHECK(!deadline_table_take_due(&table, clock_ms + id + 1, &due));
    }
    timers_set(2, 1);
    timers_set(2, 65536);
    CHECK(!deadline_table_take_due(&table, clock_ms + 65535, &due));
    CHECK(deadline_table_take_due(&table, clock_ms + 65536, &due));
    CHECK(due.kind == DEADLINE_SCENE_TIMER && due.owner == 0 && due.number == 2);
    CHECK(!deadline_table_take_due(&table, clock_ms + 65536, &due));
    timers_set(2, INT32_MAX);
    CHECK(!deadline_table_take_due(&table, clock_ms + INT32_MAX - 1, &due));
    CHECK(deadline_table_take_due(&table, clock_ms + INT32_MAX, &due));
    CHECK(due.number == 2);
    /* timers.h: zero cancels the chosen ID only, for every scene timer. */
    for (int cancelled = 0; cancelled < TIMERS_COUNT; cancelled++) {
        for (int id = 0; id < TIMERS_COUNT; id++) {
            timers_set(id, id + 1);
        }
        /* deadlines.h: identities include kind, owner and number. Cancelling
         * a scene timer must leave application polls and alarms intact. */
        const deadline_id_t unrelated[] = { { DEADLINE_POLL, 1, cancelled },
                                            { DEADLINE_ALARM, 2, cancelled },
                                            { DEADLINE_POLL, 3, cancelled + 1 } };
        for (size_t i = 0; i < sizeof unrelated / sizeof unrelated[0]; i++) {
            CHECK(deadline_table_set(&table, unrelated[i], clock_ms + 100 + (int64_t)i, true));
        }
        timers_set(cancelled, 0);
        timers_set(cancelled, 0);
        for (int id = 0; id < TIMERS_COUNT; id++) {
            if (id != cancelled) {
                CHECK(deadline_table_take_due(&table, clock_ms + id + 1, &due));
                CHECK(due.kind == DEADLINE_SCENE_TIMER && due.owner == 0 && due.number == id);
            }
        }
        for (size_t i = 0; i < sizeof unrelated / sizeof unrelated[0]; i++) {
            CHECK(deadline_table_take_due(&table, clock_ms + 100 + (int64_t)i, &due));
            CHECK(due.kind == unrelated[i].kind && due.owner == unrelated[i].owner &&
                  due.number == unrelated[i].number);
        }
        CHECK(!deadline_table_take_due(&table, INT64_MAX, &due));
    }
}

static void timer_failure(void)
{
    reset_case();
    /* deadlines.h/table.h: refused admission creates no deadline; existing
     * identities remain usable. timers.h: a later successful start delivers. */
    reject_deadline = true;
    timers_set(3, 1);
    CHECK(deadline_table_nearest(&table) == DEADLINE_NONE);
    reject_deadline = false;
    timers_set(3, 1);
    deadline_id_t due = { .kind = -1, .number = -1 };
    CHECK(deadline_table_take_due(&table, clock_ms + 1, &due) && due.number == 3);
}

static void factory_reset(void)
{
    reset_case();
    /* specification.md, Web UI, POST /api/reset: only a requested reset erases
     * settings and application stores on the way up. app_kv.h: before opening. */
    restart();
    CHECK(nvs_fake_has("nvs", "cfg", "language"));
    CHECK(nvs_fake_has("appkv", "a.clock", "count"));
    reset_mark_factory();
    CHECK(nvs_fake_has("nvs", "cfg", "language"));
    CHECK(nvs_fake_has("appkv", "a.clock", "count"));
    restart();
    CHECK(!nvs_fake_has("nvs", "cfg", "language"));
    CHECK(!nvs_fake_has("appkv", "a.clock", "count"));
    CHECK(nvs_fake_has("other", "sentinel", "keep"));
    nvs_fake_put_u8("nvs", "cfg", "language", 2);
    nvs_fake_put_u8("appkv", "a.clock", "count", 10);
    restart();
    CHECK(nvs_fake_has("nvs", "cfg", "language"));
    CHECK(nvs_fake_has("appkv", "a.clock", "count"));
}

static void damaged_request(void)
{
    reset_case();
    /* specification.md, Web UI POST /api/reset: only a requested reset erases;
     * unrelated retained RTC bytes are not a request,
     * even when the two words happen to complement each other. */
    s_fr_magic = 0x13579bdf;
    s_fr_check = ~s_fr_magic;
    restart();
    CHECK(nvs_fake_has("nvs", "cfg", "language"));
    CHECK(nvs_fake_has("appkv", "a.clock", "count"));
    for (unsigned bit = 0; bit < 32; bit++) {
        for (int part = 0; part < 2; part++) {
            reset_case();
            reset_mark_factory();
            if (part == 0) {
                s_fr_magic ^= UINT32_C(1) << bit;
            } else {
                s_fr_check ^= UINT32_C(1) << bit;
            }
            /* specification.md POST /api/reset: a corrupted request must not
             * turn a normal startup into a destructive reset. */
            restart();
            CHECK(nvs_fake_has("nvs", "cfg", "language"));
            CHECK(nvs_fake_has("appkv", "a.clock", "count"));
        }
    }
}

static void erase_failure(void)
{
    for (int part = 0; part < 2; part++) {
        reset_case();
        reset_mark_factory();
        reject_erase = part == 0;
        reject_app_erase = part == 1;
        expecting_fatal = true;
        /* ESP-IDF esp_err.h: ESP_ERROR_CHECK terminates on a non-OK result.
         * app_kv_erase_all has no error return. Do not assume flash contents
         * or the ordering of erases after either operation fails. */
        if (setjmp(fatal) == 0) {
            restart();
        }
        CHECK(part == 0 ? erase_failed : app_erase_failed);
        CHECK(fatal_observed == (part == 0));
    }
}

static void stale_and_repeated_requests(void)
{
    for (unsigned repeats = 1; repeats <= 3; repeats++) {
        reset_case();
        s_fr_magic = UINT32_MAX;
        s_fr_check = 0x13579bdf;
        /* specification.md POST /api/reset: a request replaces
         * stale RTC contents; repeated requests still erase both stores once,
         * on the next startup, and never while marking the request. */
        restart();
        CHECK(nvs_fake_has("nvs", "cfg", "language"));
        CHECK(nvs_fake_has("appkv", "a.clock", "count"));
        for (unsigned i = 0; i < repeats; i++) {
            reset_mark_factory();
        }
        CHECK(nvs_fake_has("nvs", "cfg", "language"));
        CHECK(nvs_fake_has("appkv", "a.clock", "count"));
        restart();
        CHECK(!nvs_fake_has("nvs", "cfg", "language"));
        CHECK(!nvs_fake_has("appkv", "a.clock", "count"));
        CHECK(nvs_fake_has("other", "sentinel", "keep"));
        nvs_fake_put_u8("nvs", "cfg", "language", 2);
        nvs_fake_put_u8("appkv", "a.clock", "count", 10);
        restart();
        CHECK(nvs_fake_has("nvs", "cfg", "language"));
        CHECK(nvs_fake_has("appkv", "a.clock", "count"));
    }
}

int main(int argc, char **argv)
{
    (void)argv;
    setvbuf(stdout, NULL, _IONBF, 0);
    void (*cases[])(void) = { timers,          timer_failure, factory_reset,
                              damaged_request, erase_failure, stale_and_repeated_requests };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        cases[argc > 1 ? sizeof cases / sizeof cases[0] - 1 - i : i]();
    }
    reset_case();
    REPORT();
}
