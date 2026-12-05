/* SPDX-License-Identifier: MIT */
/* The TCP exchange against a real peer on the loopback: how it ends, what it delivers and how
 * it fails. A connection that never opens and a name that does not resolve need a network and
 * are not tested here. */
#include "tinytest.h"

#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <time.h>

#include "lwip/sockets.h"

#include "host_api.h"
#include "poller_tcp.h"

typedef enum {
    PEER_ANSWERS_AND_WAITS,  /* reads the command, answers, keeps the connection */
    PEER_ANSWERS_AND_CLOSES, /* answers and closes */
    PEER_IS_SILENT,          /* reads the command and says nothing */
    PEER_NEVER_STOPS,        /* a byte every 20 ms until the other side leaves */
    PEER_RESETS,             /* answers in part and resets the connection */
} peer_kind_t;

static struct {
    int         listener, port;
    peer_kind_t kind;
    size_t      answer_bytes; /* of 'x', or the text below when 0 */
    const char *answer;
    uint8_t     command[HOST_TCP_DATA_MAX];
    size_t      command_length; /* what the peer is to wait for, and then what it read */
    pthread_t   thread;
} peer;

static void pause_ms(int milliseconds)
{
    struct timespec time = { .tv_sec = milliseconds / 1000, .tv_nsec = (milliseconds % 1000) * 1000000L };
    nanosleep(&time, NULL);
}

static void *serve(void *unused)
{
    (void)unused;
    /* A client that never comes must not hang the test: its failure is to be reported. */
    fd_set listeners;
    FD_ZERO(&listeners);
    FD_SET(peer.listener, &listeners);
    struct timeval patience = { .tv_sec = 10 };
    if (select(peer.listener + 1, &listeners, NULL, NULL, &patience) <= 0) {
        return NULL;
    }
    int    connection = accept(peer.listener, NULL, NULL);
    size_t wanted = peer.command_length, read_bytes = 0;
    while (read_bytes < wanted) {
        ssize_t count = recv(connection, peer.command + read_bytes, wanted - read_bytes, 0);
        if (count <= 0) {
            break;
        }
        read_bytes += (size_t)count;
    }
    peer.command_length = read_bytes;
    if (peer.kind == PEER_NEVER_STOPS) {
        while (send(connection, "x", 1, 0) == 1) {
            pause_ms(20);
        }
    } else if (peer.kind != PEER_IS_SILENT) {
        if (peer.answer_bytes > 0) {
            char *bytes = malloc(peer.answer_bytes);
            memset(bytes, 'x', peer.answer_bytes);
            size_t sent = 0;
            while (sent < peer.answer_bytes) {
                ssize_t count = send(connection, bytes + sent, peer.answer_bytes - sent, 0);
                if (count <= 0) {
                    break;
                }
                sent += (size_t)count;
            }
            free(bytes);
        } else {
            send(connection, peer.answer, strlen(peer.answer), 0);
        }
    }
    if (peer.kind == PEER_RESETS) {
        pause_ms(50);
        const struct linger at_once = { .l_onoff = 1, .l_linger = 0 };
        setsockopt(connection, SOL_SOCKET, SO_LINGER, &at_once, sizeof at_once);
    } else if (peer.kind != PEER_ANSWERS_AND_CLOSES) {
        /* Stays until the other side closes. */
        char    rest;
        ssize_t count;
        while ((count = recv(connection, &rest, 1, 0)) > 0) {
        }
    }
    close(connection);
    return NULL;
}

static void peer_start(peer_kind_t kind, const char *answer, size_t answer_bytes, size_t command_length)
{
    peer.kind = kind;
    peer.answer = answer;
    peer.answer_bytes = answer_bytes;
    peer.command_length = command_length;
    peer.listener = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t          size = sizeof address;
    CHECK(bind(peer.listener, (struct sockaddr *)&address, sizeof address) == 0);
    CHECK(listen(peer.listener, 1) == 0);
    CHECK(getsockname(peer.listener, (struct sockaddr *)&address, &size) == 0);
    peer.port = ntohs(address.sin_port);
    CHECK(pthread_create(&peer.thread, NULL, serve, NULL) == 0);
}

static void peer_stop(void)
{
    pthread_join(peer.thread, NULL);
    close(peer.listener);
}

static int64_t clock_ms(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

static struct {
    int    pieces, last_flags, first_flags, refuse_at;
    size_t total, first_length, last_length;
    char   text[64];
    bool   only_x;
} got;

static bool take(void *context, const uint8_t *data, size_t length, int flags)
{
    CHECK(context == &got);
    if (got.pieces == 0) {
        got.first_flags = flags;
        got.first_length = length;
    }
    got.pieces++;
    got.last_flags = flags;
    got.last_length = length;
    for (size_t i = 0; i < length; i++) {
        got.only_x = got.only_x && data[i] == 'x';
        if (got.total + i < sizeof got.text - 1) {
            got.text[got.total + i] = (char)data[i];
        }
    }
    got.total += length;
    return got.pieces != got.refuse_at;
}

static uint8_t piece[HOST_DATA_CHUNK_MAX], next[HOST_DATA_CHUNK_MAX];

static int exchange_with(int port, const char *command, int quiet_ms, int listen_ms, size_t answer_max,
                         int refuse_at, int *took_ms)
{
    memset(&got, 0, sizeof got);
    got.only_x = true;
    got.refuse_at = refuse_at;
    poller_tcp_exchange_t exchange = {
        .name = "127.0.0.1",
        .port = port,
        .data = (const uint8_t *)command,
        .data_length = (int)strlen(command),
        .quiet_ms = quiet_ms,
        .listen_ms = listen_ms,
        .connect_ms = 2000,
        .answer_max = answer_max,
        .piece = piece,
        .next = next,
        .now_ms = clock_ms,
        .deliver = take,
        .context = &got,
    };
    int64_t started_ms = clock_ms();
    int     result = poller_tcp_exchange(&exchange);
    *took_ms = (int)(clock_ms() - started_ms);
    return result;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    int took_ms;

    /* The command arrives whole; the answer is one piece, first and last, once the peer has been
     * silent for quiet_ms, long before listen_ms. */
    peer_start(PEER_ANSWERS_AND_WAITS, "pong", 0, 4);
    CHECK(exchange_with(peer.port, "ping", 400, 5000, 65536, 0, &took_ms) == POLLER_TCP_DONE);
    peer_stop();
    CHECK(peer.command_length == 4 && memcmp(peer.command, "ping", 4) == 0);
    CHECK(got.pieces == 1 && got.last_flags == (HOST_DATA_FIRST | HOST_DATA_LAST));
    CHECK_STR(got.text, "pong");
    CHECK(took_ms >= 400 && took_ms < 3000);

    /* A peer that closes ends the exchange at once. */
    peer_start(PEER_ANSWERS_AND_CLOSES, "bye", 0, 4);
    CHECK(exchange_with(peer.port, "ping", 3000, 5000, 65536, 0, &took_ms) == POLLER_TCP_DONE);
    peer_stop();
    CHECK(got.pieces == 1 && got.last_flags == (HOST_DATA_FIRST | HOST_DATA_LAST));
    CHECK_STR(got.text, "bye");
    CHECK(took_ms < 1500);

    /* Nothing came: one empty piece, first and last. No bytes to send is an exchange too. */
    peer_start(PEER_IS_SILENT, NULL, 0, 0);
    CHECK(exchange_with(peer.port, "", 100, 5000, 65536, 0, &took_ms) == POLLER_TCP_DONE);
    peer_stop();
    CHECK(got.pieces == 1 && got.total == 0 && got.last_flags == (HOST_DATA_FIRST | HOST_DATA_LAST));
    CHECK(took_ms >= 100 && took_ms < 2000);

    /* Without quiet_ms the exchange listens for the whole of listen_ms. */
    peer_start(PEER_ANSWERS_AND_WAITS, "pong", 0, 4);
    CHECK(exchange_with(peer.port, "ping", 0, 300, 65536, 0, &took_ms) == POLLER_TCP_DONE);
    peer_stop();
    CHECK(got.pieces == 1 && got.total == 4 && took_ms >= 300 && took_ms < 2000);

    /* A peer that never falls silent is left at listen_ms, and what it sent is a whole answer. */
    peer_start(PEER_NEVER_STOPS, NULL, 0, 4);
    CHECK(exchange_with(peer.port, "ping", 500, 500, 65536, 0, &took_ms) == POLLER_TCP_DONE);
    peer_stop();
    CHECK(got.pieces == 1 && got.total >= 3 && got.only_x);
    CHECK(got.last_flags == (HOST_DATA_FIRST | HOST_DATA_LAST));
    CHECK(took_ms >= 500 && took_ms < 3000);

    /* A long answer comes in whole pieces: the first marked first, only the last marked last. */
    peer_start(PEER_ANSWERS_AND_CLOSES, NULL, 2 * HOST_DATA_CHUNK_MAX + 952, 4);
    CHECK(exchange_with(peer.port, "ping", 1000, 5000, 65536, 0, &took_ms) == POLLER_TCP_DONE);
    peer_stop();
    CHECK(got.pieces == 3 && got.total == 2 * HOST_DATA_CHUNK_MAX + 952 && got.only_x);
    CHECK(got.first_flags == HOST_DATA_FIRST && got.first_length == HOST_DATA_CHUNK_MAX);
    CHECK(got.last_flags == HOST_DATA_LAST && got.last_length == 952);

    /* An answer of exactly one piece is still one piece, first and last. */
    peer_start(PEER_ANSWERS_AND_CLOSES, NULL, HOST_DATA_CHUNK_MAX, 4);
    CHECK(exchange_with(peer.port, "ping", 1000, 5000, 65536, 0, &took_ms) == POLLER_TCP_DONE);
    peer_stop();
    CHECK(got.pieces == 1 && got.total == HOST_DATA_CHUNK_MAX);
    CHECK(got.last_flags == (HOST_DATA_FIRST | HOST_DATA_LAST));

    /* More than the limit fails the exchange; no piece is marked last. */
    peer_start(PEER_ANSWERS_AND_WAITS, NULL, 5000, 4);
    CHECK(exchange_with(peer.port, "ping", 1000, 5000, 3000, 0, &took_ms) == HOST_FAILED_TOO_LARGE);
    peer_stop();
    CHECK((got.last_flags & HOST_DATA_LAST) == 0);

    /* A refused piece stops the reading. */
    peer_start(PEER_ANSWERS_AND_WAITS, NULL, 3 * HOST_DATA_CHUNK_MAX, 4);
    CHECK(exchange_with(peer.port, "ping", 1000, 5000, 65536, 1, &took_ms) == POLLER_TCP_UNWANTED);
    peer_stop();
    CHECK(got.pieces == 1 && got.first_flags == HOST_DATA_FIRST);

    /* A connection reset before the end is no answer, whatever came before. */
    peer_start(PEER_RESETS, "half", 0, 4);
    CHECK(exchange_with(peer.port, "ping", 2000, 5000, 65536, 0, &took_ms) == HOST_FAILED_NO_ANSWER);
    peer_stop();
    CHECK(got.pieces == 0);

    /* Nobody listens on the port. */
    int closed_port = peer.port;
    CHECK(exchange_with(closed_port, "ping", 100, 500, 65536, 0, &took_ms) == HOST_FAILED_NO_ANSWER);
    CHECK(got.pieces == 0 && took_ms < 1500);

    REPORT();
}
