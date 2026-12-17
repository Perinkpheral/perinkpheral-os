# 0021. Signal bars in the header's Wi-Fi icon

- Date: 2026-12-17
- Status: accepted

## Context

The header's Wi-Fi icon had two states: three bars when Wi-Fi has an address, the same
icon struck through without one. The owner asked for the bars to follow the access
point's signal. Constraints:

- Principle 1: no motion, a conservative refresh policy. A signal that swings over a
  boundary must not refresh the panel back and forth.
- No extra wake-up or radio work for the icon.
- Without a connection the icon does not grade how bad the network is.

## Decision

- Bars from the RSSI of the access point, read with `esp_wifi_sta_get_rssi()`: the
  driver keeps the value of received beacons; the read sends nothing.
- RSSI is a logarithm of power already, so the boundaries are equal steps of it, 10 dB
  each:

  | Bars | RSSI |
  |---|---|
  | 3 | -67 dBm and above |
  | 2 | -77 to -68 dBm |
  | 1 | below -77 dBm |

  -67 dBm is the level commonly planned for calls and video in Wi-Fi survey practice;
  association becomes unreliable near -90 dBm.
- Hysteresis: a bar changes only when the signal is 4 dB past the boundary (a dead band
  of 8 dB around each boundary). The first reading after a connection sets the bars
  without the margin.
- The signal is read where the header's status is already read: on every header draw
  and on every status check (Wi-Fi events, the date deadline). Nothing is scheduled for
  it. In the date mode the bars may stay older than the signal until the next draw.
- Radio asleep (power saving): the bars of the last connection stay. Dropping them to
  three would redraw the header twice on every poll.
- No connection: the struck icon with three bars; the kept bars are dropped and the next
  connection starts anew.
- Icons: `HOST_ICON_SIGNAL_LOW` and `HOST_ICON_SIGNAL_MEDIUM` appended to ABI 3 with
  `HOST_SINCE` 0.5.0. A missing bar is drawn as a stub of one line on the baseline: the
  icon keeps the width and the baseline of the full one, so the header's text does not
  move. The header places all three by the ink of `HOST_ICON_SIGNAL`, so the icon does not
  move vertically either.
- Pure module `firmware/components/net/signal_bars.c`, host-tested in
  `test_signal_bars.c`; state and locking in `firmware/main/status.c`.

## Evidence

- Host tests: `test_signal_bars`, `test_status`, `test_scenes`.
- Simulator scenario `firmware/test/sim/signal-bars`: three, two and one bar, and both
  margins; pictures inspected.
- No device measurement: the RSSI swing of a device at rest on the bench has not been
  recorded, and the 4 dB margin is an estimate.

## Consequences

- Firmware 0.5.0 (MINOR): two icons appended to the contract.
- A bar change redraws the header with a partial refresh, at most as often as the
  signal crosses a boundary by more than the margin.

## Reopen when

- A bench log shows the signal of a device at rest swinging more than 8 dB, or the bars
  changing more than a few times a day.
