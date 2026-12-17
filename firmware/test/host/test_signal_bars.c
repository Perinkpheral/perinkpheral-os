/* SPDX-License-Identifier: MIT */
#include "tinytest.h"
#include "signal_bars.h"

/* Without bars shown the signal decides alone. */
static void test_first_reading(void)
{
    CHECK(signal_bars_next(SIGNAL_BARS_NONE, -40) == 3);
    CHECK(signal_bars_next(SIGNAL_BARS_NONE, SIGNAL_BARS_THREE_DBM) == 3);
    CHECK(signal_bars_next(SIGNAL_BARS_NONE, SIGNAL_BARS_THREE_DBM - 1) == 2);
    CHECK(signal_bars_next(SIGNAL_BARS_NONE, SIGNAL_BARS_TWO_DBM) == 2);
    CHECK(signal_bars_next(SIGNAL_BARS_NONE, SIGNAL_BARS_TWO_DBM - 1) == 1);
    CHECK(signal_bars_next(SIGNAL_BARS_NONE, -127) == 1);
}

/* A boundary is crossed only by more than the margin, in either direction. */
static void test_hysteresis(void)
{
    const int margin = SIGNAL_BARS_HYSTERESIS_DB;
    CHECK(signal_bars_next(3, SIGNAL_BARS_THREE_DBM - margin) == 3);
    CHECK(signal_bars_next(3, SIGNAL_BARS_THREE_DBM - margin - 1) == 2);
    CHECK(signal_bars_next(2, SIGNAL_BARS_THREE_DBM + margin - 1) == 2);
    CHECK(signal_bars_next(2, SIGNAL_BARS_THREE_DBM + margin) == 3);
    CHECK(signal_bars_next(2, SIGNAL_BARS_TWO_DBM - margin) == 2);
    CHECK(signal_bars_next(2, SIGNAL_BARS_TWO_DBM - margin - 1) == 1);
    CHECK(signal_bars_next(1, SIGNAL_BARS_TWO_DBM + margin - 1) == 1);
    CHECK(signal_bars_next(1, SIGNAL_BARS_TWO_DBM + margin) == 2);
}

/* A signal swinging over a boundary within the margin keeps the bars. */
static void test_swing(void)
{
    int bars = signal_bars_next(SIGNAL_BARS_NONE, -66);
    for (int step = 0; step < 100; step++) {
        bars = signal_bars_next(bars, step % 2 == 0 ? -63 : -70);
        CHECK(bars == 3);
    }
}

/* A large change moves as far as the margin allows: one bar or two. */
static void test_jump(void)
{
    CHECK(signal_bars_next(3, -90) == 1);
    CHECK(signal_bars_next(3, SIGNAL_BARS_TWO_DBM - 1) == 2);
    CHECK(signal_bars_next(1, -40) == 3);
    CHECK(signal_bars_next(1, SIGNAL_BARS_THREE_DBM) == 2);
}

int main(void)
{
    test_first_reading();
    test_hysteresis();
    test_swing();
    test_jump();
    REPORT();
}
