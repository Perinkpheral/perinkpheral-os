# 0014: One TCP exchange per request for applications

Date: 2026-12-05

Status: accepted

## Context

Applications have no sockets.
Manifest polls and `http_send()` go through one queue, one request at a time for the device.
An application instance is unloaded whenever it leaves the screen and between background deliveries.
The radio can be off between requests.
The poller owns one of the twelve lwIP sockets.

Some local devices speak a framed binary protocol over plain TCP and have no HTTP interface.
The first case is the MeshCore companion protocol of a node on the local network.
An HTTP bridge on the local network was considered for it and not chosen by the owner.

ABI 3 is frozen and the current phase accepts no new calls.
The owner approved this addition on 2026-12-05 as a stamped ABI 3 addition.
Firmware 0.3.0 was already released without it, so the call is stamped 0.4.0 and `VERSION` is raised
to 0.4.0 with it: a stamped addition is a MINOR release.

## Decision

Applications get no socket.
They get one call, `raw_tcp_send()`, that queues one exchange:
Perinkpheral OS connects, sends the application's bytes, delivers what the peer sends back
through `app_on_data()`, and closes the connection.
The exchange is a request in the existing queue, with the existing tags, limits, permission check,
background delivery and recovery.
No export, struct, manifest key or privilege is added.

### The declaration (`sdk/host/net.h`)

```c
/* Queues one TCP exchange: connect, send `data`, deliver what the peer
 * sends back, close. An application has no socket and no connection that
 * outlives the exchange; a conversation is one exchange per step, or all
 * its commands in one `data` when the peer accepts them in a row.
 *
 * address:   "tcp://host:port", printable ASCII, at most 511 bytes after
 *            expansion. The port is required, 1..65535. No user
 *            information, path, query or fragment. {{key}} is expanded as
 *            in an http_send() URL; a url setting may stand as the whole
 *            address ("{{node}}"). Plain TCP only: no TLS.
 * Destination: only hosts listed under "hosts" in the manifest, with the
 *            port named. A literal entry authorizes it only as
 *            "name:port" with the same port; an entry without a port
 *            authorizes no TCP destination. A url setting entry
 *            authorizes it when the setting's value is "tcp://host:port"
 *            with the same host and port; a setting holding an http or
 *            https address authorizes no TCP destination, and a setting
 *            holding a tcp address no HTTP destination.
 * data:      0..HOST_TCP_DATA_MAX bytes, copied at queue time, sent as
 *            they are. Not template-expanded.
 * Answer:    delivered through app_on_data() in pieces of at most
 *            HOST_DATA_CHUNK_MAX bytes, with `tag` as the request number
 *            and http_status 0, on or off the screen, as for http_send().
 *            Receiving starts when the last byte of `data` is sent and
 *            ends, with HOST_DATA_LAST, at the first of:
 *              - the peer closes the connection;
 *              - no byte arrives for quiet_ms;
 *              - listen_ms have passed since receiving started.
 *            The time Perinkpheral OS takes to deliver a piece counts
 *            for neither quiet_ms nor listen_ms, so an answer of many
 *            pieces can take longer than listen_ms on the clock.
 *            An exchange that received nothing is one call with length 0
 *            and HOST_DATA_FIRST | HOST_DATA_LAST. HOST_DATA_LAST says
 *            that Perinkpheral OS stopped listening, not that the peer
 *            had finished: the application's protocol tells a whole
 *            answer from a cut one. Bytes that arrive after the end are
 *            dropped with the connection.
 * quiet_ms:  HOST_TCP_QUIET_MIN_MS..listen_ms, or 0 to listen for the
 *            whole of listen_ms. It also bounds the wait for the first
 *            byte.
 * listen_ms: HOST_TCP_QUIET_MIN_MS..HOST_TCP_LISTEN_MAX_MS. The radio is
 *            on for the whole exchange: ask for no more than the peer
 *            needs.
 * tag:       as for http_send(), from the same numbers; the two calls
 *            share HOST_HTTP_PENDING_MAX and the queue's 16 KB budget.
 *
 * Failures arrive as HOST_DATA_FAILED and discard earlier pieces:
 * HOST_FAILED_NO_NETWORK; HOST_FAILED_NO_ANSWER when the name does not
 * resolve, the connection is refused or is reset before the end;
 * HOST_FAILED_TIMEOUT when connecting and sending take longer than
 * HOST_TCP_CONNECT_MS, not counting the lookup of a name;
 * HOST_FAILED_NOT_ALLOWED when the destination is
 * no longer authorized at send time; HOST_FAILED_TOO_LARGE when more
 * than HOST_TCP_ANSWER_MAX bytes arrive; HOST_FAILED_NO_MEMORY. An answer
 * that no instance received to its end is delivered to a new instance
 * as HOST_FAILED_NO_ANSWER, as for http_send().
 *
 * An exchange is never repeated by Perinkpheral OS: the peer may have
 * acted on `data` although the answer was lost. Recovery asks the
 * application's automatic polls again as after a failed http_send().
 * The connection is never kept or reused, and a kept HTTP connection is
 * closed first.
 *
 * Inside app_on_data() for an exchange, answer_info() gives status 0 or
 * the failure code, length -1 and empty strings; answer_header() returns
 * HOST_ERR_NOT_FOUND; answer_item() returns -1. The answer is always raw:
 * neither app_on_picked() nor app_on_document() is called for it.
 *
 * Returns HOST_OK; HOST_ERR_ARGUMENT for a malformed address, a
 * destination outside the manifest hosts, an unset {{key}} or values
 * outside the limits, with no callback; HOST_ERR_NO_SPACE as
 * http_send(). */
#define HOST_TCP_DATA_MAX      512
#define HOST_TCP_ANSWER_MAX    (64 * 1024)
#define HOST_TCP_QUIET_MIN_MS  50
#define HOST_TCP_LISTEN_MAX_MS 10000
#define HOST_TCP_CONNECT_MS    10000
#define HOST_SINCE_raw_tcp_send "0.4.0"
#define HOST_SINCE_HOST_TCP_DATA_MAX "0.4.0"
#define HOST_SINCE_HOST_TCP_ANSWER_MAX "0.4.0"
#define HOST_SINCE_HOST_TCP_QUIET_MIN_MS "0.4.0"
#define HOST_SINCE_HOST_TCP_LISTEN_MAX_MS "0.4.0"
#define HOST_SINCE_HOST_TCP_CONNECT_MS "0.4.0"
HOST_IMPORT(raw_tcp_send,
            int32_t raw_tcp_send(int32_t tag, const char *address, int32_t address_length,
                                 const void *data, int32_t data_length,
                                 int32_t quiet_ms, int32_t listen_ms));
```

Wasm type `i(iiiiiii)`, `grant=none`.

### Settings

A `url` setting accepts `tcp://host:port` beside `http://` and `https://` addresses.
The port is required for `tcp`.
The setting stays the user's to write and read-only to the application, and changing it deletes the
declared secrets as today.
This widens the accepted input of an existing setting type.
A package that needs it imports `raw_tcp_send`, so the build already sets its firmware minimum to 0.4.0.

A manifest for a node the user configures:

```json
"hosts": ["{{node}}"],
"polls": [{ "every": "{{refresh}}" }],
"settings": [{ "key": "node", "type": "url", "title": "Node address", "required": true }]
```

### Why these rules

- **An exchange, not a socket.** A connection cannot outlive an instance that is unloaded between
  answers, and a held connection would hold the radio and the poller's one socket.
- **Three ways to end.** A TCP stream has no end of answer. Silence ends a request-response
  exchange early. The listen limit ends an exchange with a peer that never falls silent. It ends
  with `HOST_DATA_LAST`, not a failure: the bytes received are valid, and the peer may already have
  consumed the commands.
- **No repeat.** A command can change the peer's state. MeshCore `GET_MESSAGE` removes the message
  from the node's queue.
- **The port is always named.** No TCP port is implied by a scheme, and a manifest entry without a
  port must not open every service of a host.
- **A setting authorizes its own scheme only.** An application installed to read a server's HTTP
  API does not gain a byte stream to the same port.
- **No TLS.** The device permits one TLS connection and the first use does not need it. A later
  `tcps://` scheme can be added without changing this call.

## Evidence

Measured on 2026-12-05 against a MeshCore node (Heltec V4.3, firmware v1.19) on the local network,
from a desktop computer, not from the device:
five framed commands (`APP_START`, `DEVICE_QUERY`, two `GET_CHANNEL`, `BATTERY`) written in one
`send` returned five framed answers, 274 bytes, the last 190 ms after the write.
One exchange therefore carries a whole refresh of that application.

The node also sends unsolicited frames (`0x88` RF log data, `MESSAGES_WAITING`).
How often they arrive on a busy mesh was not measured; they are the reason the listen limit ends an
exchange normally.

No firmware measurement exists: memory of an exchange, connection time with the radio in power
saving, and the smallest reliable `quiet_ms` on the device are untested.

## Implementation

- `firmware/main/poller_tcp.c` is the transport: a non-blocking socket, every wait on it bounded by the
  exchange's own clocks (the lookup of a name is the resolver's and takes none of `HOST_TCP_CONNECT_MS`), no watchdog and no ESP-IDF beyond lwIP's socket names.
- An exchange travels the request path as a request of the internal method `APP_REQUEST_TCP`:
  `app_api_data.c` validates the arguments, `poller.c` checks the destination and queues it,
  `poller_session.c` authorizes it again and delivers the pieces.
- The two times are kept in the 4 bytes the device's build pads a queue record with, so a waiting
  request takes no more of the 16 KB than before.
- The answer's headers carry a raw-only mark, so the manifest's `format` cannot turn it into a
  document.
- The five limits carry their own `HOST_SINCE_` stamps beside the call's; the snapshot requires one
  for every new entry.
- The time a piece takes to deliver counts for neither `quiet_ms` nor `listen_ms`: the peer was not
  silent while the application was being loaded.
- The simulator runs the same transport on the computer's sockets, or answers from a mock kept
  under the address.

## Validation

- Host tests: the transport against a real peer on the loopback (answer and silence, close, no
  answer, no `quiet_ms`, a peer that never stops, whole pieces, the size limit, an unwanted rest, a
  reset, a closed port); the session with a scripted transport; admission in the poller; the queue
  record; address and permission rules; the call's arguments in the probe; a simulator scenario.
- Measured on 2026-12-05 in the simulator on a desktop computer, with the transport above and no
  mock: one exchange with the MeshCore node (`APP_START` and `BATTERY` in one write,
  `quiet_ms` 400, `listen_ms` 3000) delivered 83 bytes in two frames with status 0.
- The firmware builds with ESP-IDF v5.5.5.
- Not validated: any run on the device. A connection that never opens and a name that does not
  resolve have no host test.

## Consequences

- One import is added to ABI 3 with the stamp 0.4.0; the six steps of "Adding a call" in
  `AGENTS.md` apply, and `sdk/abi/3.txt` is extended with `contract snapshot`.
- `poller_session.c` gains a second transport beside the HTTP client, on the same task, socket
  budget, memory admission and radio hold.
- Host matching learns the `tcp` scheme; the settings form and `/api/apps/settings` accept it for a
  `url` setting.
- The stand-in host and the simulator need a mock for an exchange.
- The specification, the guide (English and Russian), `SECURITY.md` and `CHANGES.md` describe it.
- An application reaches any service on an authorized host and port, not only an HTTP server.
  The page of an installed application shows a TCP destination as such, with its port. The
  catalog's installation row shows no destinations of any kind, as before this decision; the
  owner accepted that for now on 2026-12-05.

## Accepted as drafted

The owner accepted the contract on 2026-12-05 and named the call `raw_tcp_send`.
Three points were offered for review and stand as drafted:

1. `quiet_ms` and `listen_ms` are two arguments.
2. `HOST_TCP_DATA_MAX` is 512 and `HOST_TCP_ANSWER_MAX` is 64 KiB.
3. A literal `"name:port"` entry authorizes both HTTP and TCP to that port.

A subscription, a connection held open for pushed data, was considered on the same day and left
for a later, separate call: it holds the radio on, takes one of the twelve sockets, needs buffering
for an unloaded application, and a MeshCore node queues messages for a poll.

## Reopen when

A needed protocol requires TLS, a conversation that cannot be sent in one write, or a connection
that stays open for pushed data.
