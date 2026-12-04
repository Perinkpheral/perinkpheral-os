# 0013: One kept HTTP connection for consecutive GET requests

Date: 2026-12-04

Status: accepted

## Context

The ESP32-C6 has no PSRAM.
Perinkpheral OS permits at most one TLS connection.
The poller previously initialized and cleaned up an HTTP client for every request.
Consecutive small answers from one server therefore required separate TLS handshakes.
A list poll and a sample followed by name lookups can require several such answers.
`poll_run()` calls within one second of the previous call are deferred until that second ends.

## Decision

The poller task in `poller_session.c` owns one optional kept HTTP client.
`KEEP_CONNECTION_MS` is 3,000 ms after the request ends.
The pure transport module decides eligibility for retention and reuse.

A finished connection is retained only when all these conditions hold:

- The request was a GET without a body.
- The answer was read completely and delivered without a transport error.
- No redirect was followed.
- ESP-IDF reports a persistent connection.
- Wi-Fi is online.
- No application or network invalidation occurred during the request.

A subsequent request reuses it only for a GET without a body from the same application name.
Its expanded URL must have the same scheme, case-insensitive host name and effective port.
Application identity scopes the authentication to its trust roots and `hosts` permission.
A mismatching request frees the old client before allocating another.
An invalid or uncertain origin comparison refuses reuse.

The poller schedules a recheck for the remaining linger before sleeping.
Expiry frees the kept connection on the owning task.
Wi-Fi loss, application-list reloads and settings changes invalidate its generation and wake the task.
An active request with an invalidated generation cannot retain its connection.
Catalog and firmware fetches free it before their memory admission check.
The poller frees it before releasing its radio hold.
A failed memory admission check frees it before checking available memory again.
The linger never holds the radio on by itself.

A reused connection gets one fresh attempt if it fails before the client reports any header or data
and nothing has been delivered to the application.
`HTTP_EVENT_ON_HEADER` or `HTTP_EVENT_ON_DATA` prevents this retry.
Only a GET without a body is reused, so repeating it is harmless.
A status line or partial header alone does not prevent the retry.
Both attempts share the original request deadline.
The retry requires online Wi-Fi, an unchanged generation and an unexpired deadline.
Delivery occurs only after the attempt to be delivered is chosen.

The request watchdog watches the actual socket before request headers are sent.
The connected event registers fresh sockets.
A reused socket is registered before `open()` because that call emits no connected event for it.
The disconnected event unregisters sockets before the client's internal close paths.
Explicit URL changes, redirects and cleanup unregister the socket first.
An idle kept client has no request timer.

Each request replaces its URL, method, headers, event target, timeout, cached response and post data.
The default Host header is copied before application headers can override it.
The next request deletes all headers and restores Host, User-Agent and its own headers.
The event handler remains the same function and its request target is cleared while idle.
HTTP timing logs distinguish a kept connection and a fresh retry after a kept connection failed.
The simulator keeps its existing fetcher and does not use this firmware client.

## ESP-IDF evidence

The inspected SDK is ESP-IDF v5.5.5.
The implementation uses the public `esp_http_client_is_persistent_connection()` query.
`keep_alive_enable` configures TCP probes rather than HTTP persistence.
The manual `open`/`fetch_headers`/`read` path does not apply `perform()`'s end-of-response close policy.

The [HTTP client source](https://github.com/espressif/esp-idf/blob/v5.5.5/components/esp_http_client/esp_http_client.c)
has these relevant behaviors:

- `set_url()` closes for changed host or port, but does not separately close for a changed scheme at an unchanged explicit port.
- `set_url()` retains request headers and URL credentials when the new URL omits credentials.
- The pure reuse comparison therefore checks the scheme and exact effective port and refuses URL credentials.
- The existing manifest host comparison treats the default HTTP and HTTPS ports as equivalent; reuse requires a separate stricter origin comparison.
- `open()` calls `prepare()` to reset the HTTP parser, processed-byte count, first-line state, redirect location and authentication response state.
- `open()` retains the connected transport and sends the next request on it.
- `open()` does not clear application headers, timeout, user data, cached body bytes or the post-data pointer.
- `set_post_field(NULL, 0)` also removes Content-Type, so it runs before the current headers are installed.
- Request-header write failure closes the client internally after dispatching the disconnected event.
- Header events are dispatched only for completed header fields; status lines and partial headers are invisible to that callback.
- `fetch_headers()` can receive bytes and subsequently return EAGAIN, so that result alone does not prove an unanswered request.

## Memory estimate

An ordinary idle kept HTTPS client is estimated at about 8 KiB of retained heap.
The expected range is 6-10 KiB with no queued TCP data or partially consumed TLS record.
This is a source-based estimate, not an upper bound.

## Memory measurement

Measured on the device on 2026-12-04: free heap before and after the cleanup of the kept client.

| Connection | Closes measured | Freed, bytes |
|---|---|---|
| HTTPS | 18, nine hosts | 6,060-6,736 |
| HTTP | 3, one host | 2,736-2,772 |

The measurement covers idle connections after a completed answer.
It does not cover queued TCP data or a partially consumed TLS record.

The generated `firmware/sdkconfig` enables TLS 1.2 and asymmetric 16,384-byte input and
4,096-byte output limits.
It enables `CONFIG_MBEDTLS_DYNAMIC_BUFFER`, `CONFIG_MBEDTLS_DYNAMIC_FREE_CONFIG_DATA`
and `CONFIG_MBEDTLS_DYNAMIC_FREE_CA_CERT`.
It disables `CONFIG_MBEDTLS_SSL_KEEP_PEER_CERTIFICATE`.
These options are selected in `firmware/sdkconfig.defaults`.

The [dynamic-buffer implementation](https://github.com/espressif/esp-idf/blob/v5.5.5/components/mbedtls/port/dynamic/esp_mbedtls_dynamic_impl.c)
shrinks a consumed input record to 16 bytes and an idle output buffer to 29 bytes.
Each allocation has an 8-byte dynamic-buffer header, giving 61 bytes together before heap metadata.
The configured 20 KiB record limits are therefore not the ordinary idle buffer cost.
An unfinished input record can retain approximately 16 KiB instead.
The [read/write wrappers](https://github.com/espressif/esp-idf/blob/v5.5.5/components/mbedtls/port/dynamic/esp_ssl_tls.c)
perform this shrinking after completed reads and writes.

The ESP32-C6 compiler, GCC 14.2.0 (`esp-14.2.0_20260121`), reports these sizes with the build's configuration:

| Retained allocation | Bytes | Evidence |
| --- | ---: | --- |
| ESP-TLS object, including SSL/configuration, entropy and random-generator contexts | 1,752 | Compiled `sizeof(esp_tls_t)` |
| TLS session | 136 | Compiled `sizeof(mbedtls_ssl_session)` |
| TLS transform | 220 | Compiled `sizeof(mbedtls_ssl_transform)` |
| Two GCM contexts | 784 | Two compiled 392-byte contexts |
| Two hardware AES contexts | 68 | Two compiled 34-byte contexts |
| Idle TLS record buffers with dynamic headers | 61 | Dynamic-buffer source |
| HTTP receive and transmit buffers | 1,536 | 1,024-byte poller receive buffer and 512-byte client default transmit buffer |
| HTTP client, two data records, two buffer records, authentication record and parser/settings | 488 | ELF DWARF sizes: 224 + 96 + 48 + 48 + 32 + 40 |

These allocations total 5,045 bytes before transport objects, strings, request headers,
TCP state, negotiated cipher differences, session-ticket data and allocator metadata.
Those variable allocations produce the 6-10 KiB ordinary-idle estimate.
The cipher rows illustrate AES-GCM rather than every allowed suite.
The TCP send and receive windows are each 2,880 bytes in this configuration.
Queued TCP buffers can add memory beyond the estimate.
Application certificate contents are freed by the configured dynamic CA cleanup after verification.
A fresh client reloads application trust before a new handshake.
The firmware keeps the trust container until client cleanup.

The new connection bookkeeping occupies 561 bytes of static storage before linker padding:
552 bytes for the kept-client record, a 4-byte generation, a 4-byte Host-header pointer
and a 1-byte response-reported flag.
The Host-header copy adds its string length plus a terminator to the retained heap.
The request record adds one Boolean flag.
Cleanup releases the client, its TLS state and the copied Host header.

## Rejected alternatives

TLS session tickets save fewer round trips than keeping the authenticated connection open.
They still require a new TCP connection and a resumed TLS handshake.
A connection pool violates the limit of one TLS connection and retains more memory.

## Consequences and validation

Host tests cover the pure retention conditions, application/method/origin comparisons,
linger, invalidation, delivery completion, stale-socket retry, reported-response refusal,
request-state replacement, watchdog registration and fetch/radio cleanup.
Builds and host tests do not establish hardware acceptance.
Device validation must compare fresh and kept handshake timings and count server connections.
It must check settings/certificate changes, application replacement and removal, offline transitions,
radio sleep, server closes, partial responses and request deadlines.
It must measure retained heap, largest free block and reclamation after the linger.
No device is contacted or flashed by this change.

## Reopen when

Revisit the source assumptions when ESP-IDF changes.
Revisit the memory figures when the TLS configuration changes.
A larger connection limit requires a separate architecture decision.
