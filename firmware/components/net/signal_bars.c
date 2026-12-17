/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "signal_bars.h"

static int bars_of(int rssi_dbm)
{
    if (rssi_dbm >= SIGNAL_BARS_THREE_DBM) {
        return 3;
    }
    return rssi_dbm >= SIGNAL_BARS_TWO_DBM ? 2 : 1;
}

int signal_bars_next(int kept, int rssi_dbm)
{
    int bars = bars_of(rssi_dbm);
    if (kept < 1 || kept > SIGNAL_BARS_FULL || bars == kept) {
        return bars;
    }
    /* Measured as if the signal were the margin weaker on the way up, stronger on the way
     * down: a boundary is crossed only by more than the margin. */
    int past_margin = bars > kept ? bars_of(rssi_dbm - SIGNAL_BARS_HYSTERESIS_DB)
                                  : bars_of(rssi_dbm + SIGNAL_BARS_HYSTERESIS_DB);
    return past_margin != kept ? past_margin : kept;
}
