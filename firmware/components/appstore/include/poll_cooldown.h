/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdint.h>
#include "catalog.h"

/* Server cooldowns belong to installed application IDs and this boot. The caller holds its schedule
 * lock and supplies monotonic time. */
#define POLL_COOLDOWN_MAX CATALOG_INSTALLED_MAX

typedef struct {
    uint32_t app;
    int64_t  until_ms;
} poll_cooldown_t;

int64_t poll_cooldown_left_ms(const poll_cooldown_t *cooldowns, uint32_t app, int64_t now_ms);
void    poll_cooldown_set(poll_cooldown_t *cooldowns, uint32_t app, int seconds, int64_t now_ms);
void    poll_cooldown_keep_only(poll_cooldown_t *cooldowns, const uint32_t *owners, int count);

/* Recovery after a failed request, the same for every application. An application whose request
 * ended in a failure worth repeating has its automatic polls asked again after these delays, one
 * step per failure in a row; an answer below 400 ends the row. After the last step the polls keep
 * their pace. */
typedef enum {
    POLL_OUTCOME_NONE,  /* says nothing: a refusal that repeating does not change, no network */
    POLL_OUTCOME_OK,    /* an answer came */
    POLL_OUTCOME_RETRY, /* no answer, a timeout, no memory, an interrupted answer, 408, 429, 5xx */
} poll_outcome_t;
#define POLL_RECOVERY_STEPS 3
/* `status`: the HTTP status, or the HOST_FAILED_* code delivered in its place. */
poll_outcome_t poll_recovery_outcome(int status);
/* The same for a TCP exchange, whose answer has no status: 0 is an answer that came. */
poll_outcome_t poll_exchange_outcome(int status);
/* The delay before try number `failures` (from 0), in milliseconds; 0 when the steps are spent. */
uint32_t poll_recovery_delay_ms(int failures);
