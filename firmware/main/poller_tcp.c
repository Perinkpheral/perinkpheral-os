/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "poller_tcp.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "lwip/netdb.h"
#include "lwip/sockets.h"

#include "host_api.h"

#define NO_SOCKET (-1)

typedef struct {
    const poller_tcp_exchange_t *exchange;
    int                          socket;
} session_t;

static int64_t now_ms(const session_t *session)
{
    return session->exchange->now_ms();
}

static bool is_out_of_memory(int error)
{
    return error == ENOMEM || error == ENOBUFS || error == ENFILE || error == EMFILE;
}

enum { WAIT_READY = 0, WAIT_TIMEOUT = 1 }; /* or a HOST_FAILED_*, negative */

/* Waits until the socket can be read or written, at most to `by_ms`. A deadline already passed
 * still looks once: bytes that have arrived are not lost to a late caller. A wait that failed is
 * a failure, never the peer's silence: what came before it is not a whole answer. */
static int wait_for(const session_t *session, bool to_write, int64_t by_ms)
{
    for (;;) {
        int64_t left_ms = by_ms - now_ms(session);
        if (left_ms < 0) {
            left_ms = 0;
        }
        fd_set sockets;
        FD_ZERO(&sockets);
        FD_SET(session->socket, &sockets);
        struct timeval timeout = { .tv_sec = (long)(left_ms / 1000),
                                   .tv_usec = (long)(left_ms % 1000) * 1000 };
        int ready = select(session->socket + 1, to_write ? NULL : &sockets, to_write ? &sockets : NULL, NULL,
                           &timeout);
        if (ready >= 0) {
            return ready > 0 ? WAIT_READY : WAIT_TIMEOUT;
        }
        if (errno != EINTR) {
            return is_out_of_memory(errno) ? HOST_FAILED_NO_MEMORY : HOST_FAILED_NO_ANSWER;
        }
        /* A signal: the wait goes on to the same deadline. */
    }
}

/* Resolves the name, then opens the connection within connect_ms. The lookup is the resolver's
 * own time and takes none of connect_ms; `by_ms` gets the deadline that sending shares.
 * Returns 0 or a HOST_FAILED_*. */
static int connect_by(session_t *session, int64_t *connect_by_ms)
{
    const poller_tcp_exchange_t *exchange = session->exchange;
    char                         port[8];
    snprintf(port, sizeof port, "%d", exchange->port);
    const struct addrinfo wanted = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM };
    struct addrinfo      *found = NULL;
    int                   unresolved = getaddrinfo(exchange->name, port, &wanted, &found);
    if (unresolved != 0 || found == NULL) {
        return unresolved == EAI_MEMORY ? HOST_FAILED_NO_MEMORY : HOST_FAILED_NO_ANSWER;
    }
    int64_t by_ms = now_ms(session) + exchange->connect_ms;
    *connect_by_ms = by_ms;
    int failure = 0;
    session->socket = socket(found->ai_family, found->ai_socktype, found->ai_protocol);
    if (session->socket < 0) {
        failure = is_out_of_memory(errno) ? HOST_FAILED_NO_MEMORY : HOST_FAILED_NO_ANSWER;
        session->socket = NO_SOCKET;
    } else if (session->socket >= FD_SETSIZE) {
        failure = HOST_FAILED_NO_MEMORY; /* select() could not watch it: too many are open */
    } else if (fcntl(session->socket, F_SETFL, fcntl(session->socket, F_GETFL, 0) | O_NONBLOCK) < 0) {
        failure = HOST_FAILED_NO_ANSWER;
    } else if (connect(session->socket, found->ai_addr, found->ai_addrlen) != 0) {
        if (errno != EINPROGRESS) {
            failure = is_out_of_memory(errno) ? HOST_FAILED_NO_MEMORY : HOST_FAILED_NO_ANSWER;
        } else {
            int       waited = wait_for(session, true, by_ms);
            int       error = 0;
            socklen_t size = sizeof error;
            if (waited != WAIT_READY) {
                failure = waited == WAIT_TIMEOUT ? HOST_FAILED_TIMEOUT : waited;
            } else if (getsockopt(session->socket, SOL_SOCKET, SO_ERROR, &error, &size) != 0) {
                failure = is_out_of_memory(errno) ? HOST_FAILED_NO_MEMORY : HOST_FAILED_NO_ANSWER;
            } else if (error != 0) {
                failure = is_out_of_memory(error) ? HOST_FAILED_NO_MEMORY : HOST_FAILED_NO_ANSWER;
            } else if (now_ms(session) >= by_ms) {
                /* Open, but late: an exchange with nothing to send would otherwise go on. */
                failure = HOST_FAILED_TIMEOUT;
            }
        }
    }
    freeaddrinfo(found);
    return failure;
}

/* Sends every byte, waiting for room at most to `by_ms`. Returns 0 or a HOST_FAILED_*. */
static int send_by(const session_t *session, int64_t by_ms)
{
    const poller_tcp_exchange_t *exchange = session->exchange;
    int                          sent = 0;
    while (sent < exchange->data_length) {
        int waited = wait_for(session, true, by_ms);
        if (waited != WAIT_READY) {
            return waited == WAIT_TIMEOUT ? HOST_FAILED_TIMEOUT : waited;
        }
        /* Past the deadline nothing more is sent, although the socket has room: a late command
         * must not act on the peer. */
        if (now_ms(session) >= by_ms) {
            return HOST_FAILED_TIMEOUT;
        }
        int count = (int)send(session->socket, exchange->data + sent, (size_t)(exchange->data_length - sent),
                              0);
        if (count < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            return HOST_FAILED_NO_ANSWER;
        }
        if (count > 0) {
            sent += count;
        }
    }
    return 0;
}

/* Reads until the peer closes, falls silent for quiet_ms or listen_ms pass, and delivers the
 * bytes in whole pieces. A piece is held back until the next byte or the end, so that the last
 * one carries HOST_DATA_LAST. The time a delivery takes is not the peer's silence: both clocks
 * move on by it. */
static int receive(const session_t *session)
{
    const poller_tcp_exchange_t *exchange = session->exchange;
    uint8_t                     *piece = exchange->piece, *next = exchange->next;
    size_t                       held = 0, total = 0;
    int                          flags = HOST_DATA_FIRST;
    int64_t                      listen_by_ms = now_ms(session) + exchange->listen_ms;
    int64_t quiet_by_ms = exchange->quiet_ms > 0 ? now_ms(session) + exchange->quiet_ms : listen_by_ms;
    for (;;) {
        int64_t by_ms = quiet_by_ms < listen_by_ms ? quiet_by_ms : listen_by_ms;
        /* The listen limit is hard. A quiet limit that passed while this task was not running
         * still looks once: bytes that came in time are part of the answer. */
        int waited = now_ms(session) >= listen_by_ms ? WAIT_TIMEOUT : wait_for(session, false, by_ms);
        if (waited == WAIT_TIMEOUT) {
            break;
        }
        if (waited != WAIT_READY) {
            return waited;
        }
        bool    is_full = held == HOST_DATA_CHUNK_MAX;
        ssize_t count = is_full ? recv(session->socket, next, HOST_DATA_CHUNK_MAX, 0)
                                : recv(session->socket, piece + held, HOST_DATA_CHUNK_MAX - held, 0);
        if (count == 0) {
            break; /* the peer closed: what came is the answer */
        }
        if (count < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                continue;
            }
            return HOST_FAILED_NO_ANSWER;
        }
        total += (size_t)count;
        if (total > exchange->answer_max) {
            return HOST_FAILED_TOO_LARGE;
        }
        if (is_full) {
            int64_t before_ms = now_ms(session);
            if (!exchange->deliver(exchange->context, piece, held, flags)) {
                return POLLER_TCP_UNWANTED;
            }
            listen_by_ms += now_ms(session) - before_ms;
            flags = 0;
            uint8_t *swapped = piece;
            piece = next;
            next = swapped;
            held = (size_t)count;
        } else {
            held += (size_t)count;
        }
        quiet_by_ms = exchange->quiet_ms > 0 ? now_ms(session) + exchange->quiet_ms : listen_by_ms;
    }
    exchange->deliver(exchange->context, piece, held, flags | HOST_DATA_LAST);
    return POLLER_TCP_DONE;
}

int poller_tcp_exchange(const poller_tcp_exchange_t *exchange)
{
    session_t session = { .exchange = exchange, .socket = NO_SOCKET };
    int64_t   connect_by_ms = 0;
    int       result = connect_by(&session, &connect_by_ms);
    if (result == 0) {
        result = send_by(&session, connect_by_ms);
    }
    if (result == 0) {
        result = receive(&session);
    }
    if (session.socket != NO_SOCKET) {
        close(session.socket);
    }
    return result;
}
