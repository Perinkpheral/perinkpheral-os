/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "fetch_job.h"
#include "poller_task.h"
#include "poller_net.h"
#include "poll_memory.h"
#include "memory.h"
#include "host_api.h"
#include "events.h"
#include "wifi.h"
#include "units.h"
#include "esp_timer.h"

static int64_t fetch_uptime_ms(void)
{
    return esp_timer_get_time() / US_PER_MS;
}

typedef struct {
    const char    *url;
    size_t         max_bytes;
    poller_take_fn take;
    void          *context;
    int            http_status;
    bool           is_whole;
    int64_t        retry_at_ms;
    int64_t        wait_until_ms;
} fetch_job_t;

static fetch_job_t      *s_fetch_job;  /* the job waiting to be done, or NULL */
static SemaphoreHandle_t s_fetch_done; /* given when it is done */
static SemaphoreHandle_t s_fetch_turn; /* one caller at a time */

bool run_fetch_job(void)
{
    poller_task_lock();
    fetch_job_t *job = s_fetch_job;
    poller_task_unlock();
    if (job == NULL) {
        return false;
    }

    bool    online = wifi_is_online();
    int64_t now = fetch_uptime_ms();
    if (online && now < job->retry_at_ms) {
        poller_task_recheck(job->retry_at_ms - now);
        poller_task_rest();
        return true;
    }
    poller_net_close_connection();
    /* Looking while waiting is not a refusal: that is counted once, below. */
    bool has_space = online && memory_peek(MEMORY_FOR_A_SESSION);
    if (online && !has_space) {
        if (job->wait_until_ms == 0) {
            job->wait_until_ms = now + FETCH_MEMORY_WAIT_MS;
        }
        if (now < job->wait_until_ms) {
            int64_t left = job->wait_until_ms - now;
            int64_t delay = left < MEMORY_CHECK_AGAIN_MS ? left : MEMORY_CHECK_AGAIN_MS;
            job->retry_at_ms = now + delay;
            poller_task_recheck(delay);
            poller_task_rest();
            return true;
        }
        /* The wait is over: a final memory check, counted as a refusal when it fails. */
        has_space = memory_has(MEMORY_FOR_A_SESSION);
        if (!has_space) {
            job->http_status = HOST_FAILED_NO_MEMORY;
        }
    }

    /* The waiting caller keeps the job, callback and context alive until this task is
     * done, including when TLS was refused. */
    poller_task_lock();
    s_fetch_job = NULL;
    poller_task_unlock();
    if (has_space) {
        job->is_whole = poller_net_fetch(job->url, job->max_bytes, job->take, job->context,
                                         &job->http_status);
    }
    xSemaphoreGive(s_fetch_done);
    return true;
}

bool fetch_job_fetch(const char *url, size_t max_bytes, poller_take_fn take, void *context, int *http_status)
{
    /* The poller may itself be waiting for the main event loop to take an answer. */
    configASSERT(!events_is_host_loop());
    *http_status = 0;
    if (!poller_task_is_started() || !wifi_is_online()) {
        return false;
    }
    fetch_job_t job = { .url = url, .max_bytes = max_bytes, .take = take, .context = context };
    xSemaphoreTake(s_fetch_turn, portMAX_DELAY);
    poller_task_lock();
    s_fetch_job = &job;
    poller_task_unlock();
    poller_task_wake();
    xSemaphoreTake(s_fetch_done, portMAX_DELAY);
    xSemaphoreGive(s_fetch_turn);
    *http_status = job.http_status;
    return job.is_whole;
}

bool fetch_job_init(void)
{
    s_fetch_done = xSemaphoreCreateBinary();
    s_fetch_turn = xSemaphoreCreateMutex();
    return s_fetch_done != NULL && s_fetch_turn != NULL;
}

bool fetch_job_is_pending(void)
{
    return s_fetch_job != NULL;
}
