/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One TCP exchange of raw_tcp_send(): connect, send, deliver what comes back, close. It runs to
 * its end on the calling task and owns its socket for that time only. Every wait is bounded by
 * the exchange's own clocks, so it needs no watchdog. */

typedef struct {
    const char    *name; /* a host name or an IPv4 address, terminated */
    int            port;
    const uint8_t *data;
    int            data_length;
    int            quiet_ms; /* 0: listen for the whole of listen_ms */
    int            listen_ms;
    int            connect_ms; /* for connecting and sending together; the resolver has its own */
    size_t         answer_max; /* more bytes than this fail the exchange */
    /* Two buffers of HOST_DATA_CHUNK_MAX bytes: the piece held back until it is known whether
     * another follows, and the one being read. */
    uint8_t *piece, *next;
    int64_t (*now_ms)(void);
    /* Delivers a piece with its HOST_DATA_* flags; the data is valid until it returns. False: no
     * instance accepts the rest. */
    bool (*deliver)(void *context, const uint8_t *data, size_t length, int flags);
    void *context;
} poller_tcp_exchange_t;

#define POLLER_TCP_DONE     0 /* the last piece was delivered with HOST_DATA_LAST */
#define POLLER_TCP_UNWANTED 1 /* a piece was refused: the caller closes the answer */

/* Returns POLLER_TCP_DONE, POLLER_TCP_UNWANTED, or the HOST_FAILED_* the caller delivers:
 * HOST_FAILED_NO_ANSWER (the name did not resolve, the connection was refused or reset),
 * HOST_FAILED_TIMEOUT (connecting and sending took longer than connect_ms),
 * HOST_FAILED_TOO_LARGE or HOST_FAILED_NO_MEMORY. Nothing is delivered after a failure. */
int poller_tcp_exchange(const poller_tcp_exchange_t *exchange);

#ifdef __cplusplus
}
#endif
