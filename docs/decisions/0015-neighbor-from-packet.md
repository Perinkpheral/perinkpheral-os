# 0015. Hardware address of a client taken from its packet

- Date: 2026-12-05
- Status: accepted

## Context

After any restart (main to recovery for an update, recovery to main after it, a reset)
the device joined Wi-Fi and held an address within 5-11 s, but a browser on a wireless
client could not reach it for up to 180 s. The firmware page gave up on recovery after
its 90 s, recovery dropped "Preparing update" after its 30 s, and the confirmation
screen never appeared. A wired client reached the device within 7 s.

## Finding

lwIP learns hardware addresses only from ARP, and its table is empty after a restart.
A client that still holds the device's address sends its packets directly; the device
receives them and, to answer, broadcasts an ARP request for the client. The owner's
access points (two-node mesh, WPA3) deliver a station's broadcast to the wired side but
not to their other wireless clients, so the request is never answered. The device
answers only after the client refreshes its own entry and asks for the device again:
within seconds on Linux, after minutes on macOS.

## Decision

`firmware/components/net/neighbor.c` is lwIP's `LWIP_HOOK_IP4_INPUT` in main and in
recovery. For an IPv4 packet addressed to the device from a sender on its own network
with no table entry, it enters the sender's hardware address, read from the frame that
carried the packet, through `etharp_input()` as an ARP reply. ARP itself is unchanged.

## Evidence

Measured on the owner's device and network, ESP-IDF v5.5.5, a macOS client on 5 GHz,
the device reset while the client polled it:

| Build | Client reaches the device after boot |
| --- | --- |
| recovery 0.4.0 | 132-181 s |
| main 0.3.0 | 153-159 s |
| recovery with the hook | 12 s (address at 10.6 s) |
| main with the hook | 11 s |

- Capture on the client: no frame from the device for 131 s, then ARP replies to the
  client's own request, followed at once by the answers held back.
- One ARP request carrying the client's address pair, sent to the device from a wired
  host 25 s after a reset, made the client reach it within 1 s.
- Leaving the network before the restart, joining twice, 20 s off the air and power
  saving off did not change the time. A new station address did (6 s): the client had
  no entry and asked first.
- "Update" pressed on the firmware page with main 0.3.0 and recovery with the hook:
  confirmation screen 9.9 s after the restart.

Not measured: other access points, IPv6 (recovery and main are reached over IPv4).

## Consequences

- About 400 bytes of code in each image. One allocation of 28 bytes per new neighbour.
- A sender can enter a false address pair for an address that has no entry. ARP allows
  the same; see the home-device security level.
- Recovery changes only by cable. A device with an older recovery keeps the delay on the
  way into an update.

## Reopen when

A network is found where the device stays unreachable after joining although the client
is sending packets to it.
