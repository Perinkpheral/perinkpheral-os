/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include "poller.h"

/* Created before the poller lock and task, as part of poller_start(). */
bool fetch_job_init(void);
/* The poller lock is held by the caller. */
bool fetch_job_is_pending(void);
/* On the poller's task, before requests and polls. Waiting keeps that turn. */
bool run_fetch_job(void);

/* The public poller_fetch() entry point stays in poller.c. */
bool fetch_job_fetch(const char *url, size_t max_bytes, poller_take_fn take, void *context, int *http_status);
