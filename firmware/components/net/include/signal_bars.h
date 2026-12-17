/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* The bars of the header's connection icon, from the signal of the access point. Pure.
 *
 * RSSI is a logarithm of power already (dBm), so the bars stand on equal steps of it:
 * every bar is 10 dB, ten times the power.
 * - 3 bars: -67 dBm and above, the level a network is planned for to carry calls and video.
 * - 2 bars: -77 to -68 dBm.
 * - 1 bar: below -77 dBm; association itself fails near -90 dBm.
 *
 * The signal of a device that does not move swings by a few dB from beacon to beacon. A bar
 * changes only when the signal is SIGNAL_BARS_HYSTERESIS_DB past the boundary, so a signal
 * that sits on a boundary keeps the bars it has and does not refresh the panel. */

#define SIGNAL_BARS_NONE          0 /* nothing measured since the connection */
#define SIGNAL_BARS_FULL          3
#define SIGNAL_BARS_THREE_DBM     (-67)
#define SIGNAL_BARS_TWO_DBM       (-77)
#define SIGNAL_BARS_HYSTERESIS_DB 6 /* a device at rest swung 12 dB: decision 0021 */

/* The bars to show for `rssi_dbm` when `kept` are shown now; SIGNAL_BARS_NONE takes the
 * bars of the signal without hysteresis. */
int signal_bars_next(int kept, int rssi_dbm);

#ifdef __cplusplus
}
#endif
