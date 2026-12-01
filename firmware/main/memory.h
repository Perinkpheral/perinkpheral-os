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

/* Guards the heap of Perinkpheral OS. Applications cannot exhaust it: each runs in
 * its own fixed-size area. The heap is consumed by system work: a TLS session, a page
 * of JSON, an incoming firmware image. Each asks here first and is refused when
 * memory is short; the caller reports the refusal in its own terms ("Not enough
 * memory.", HOST_FAILED_NO_MEMORY).
 *
 * When the heap is critically short anyway, the shedders free what they can (the
 * page's connections); if that does not help, the device restarts in an orderly
 * way. */

typedef enum {
    MEMORY_FOR_A_SESSION,    /* a request over the network, TLS included */
    MEMORY_FOR_A_PAGE,       /* an answer of the web server's put together in memory */
    MEMORY_FOR_AN_UPDATE,    /* a firmware image taken in */
    MEMORY_FOR_A_PICTURE,    /* a copy of the frame on the panel, 15 KB in one block */
    MEMORY_FOR_A_GLYPH_PACK, /* sized by the upload, including compaction */
    MEMORY_NEEDS,
} memory_need_t;

/* Once, at start. */
void memory_start(void);

/* Whether there is enough memory for the need now. A refusal is counted. From any
 * task. */
bool memory_has(memory_need_t need);

/* As memory_has(), uncounted: for a caller that waits and retries, where a failed
 * check is not yet a refusal. The final attempt uses memory_has(). Enough memory for
 * a session ends a refused period, as with memory_has(). */
bool memory_peek(memory_need_t need);

/* The declared upload size plus compaction and the page's spare heap. A refusal is
 * counted. Invalid pack sizes are refused too. */
bool memory_has_glyph_pack(size_t pack_bytes);

/* `shed` is called on the main event loop when the heap is critically short and frees
 * what it can. Up to four registrations. */
void memory_on_pressure(void (*shed)(void));

/* DEADLINE_MEMORY_CHECK has come. Main event loop only. */
void memory_check(void);

typedef struct {
    uint32_t refusals;           /* requests turned away by memory_has() */
    uint32_t failed_allocations; /* failed allocations */
    uint32_t sheds;              /* times the shedders were run */
} memory_counts_t;

void memory_read(memory_counts_t *counts);

#ifdef __cplusplus
}
#endif
