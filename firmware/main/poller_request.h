/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include "poller_net.h"
#include "answer_headers.h"
#include "json_pick.h"

/* Everything one request needs in one block: too large for a stack. */
typedef struct {
    app_poll_t         poll;
    char               url[APP_URL_MAX + 1];
    host_answer_info_t response; /* from the answer headers */
    answer_headers_t   headers;
    int64_t            response_time;
    bool               response_time_captured;
    const char        *paths[JSON_PICK_PATHS_MAX];
    json_pick_t        pick;
    uint8_t            piece[HOST_DATA_CHUNK_MAX];
    uint8_t            next_piece[HOST_DATA_CHUNK_MAX];
    /* Application whose settings fill the templates; item of the list for a poll with "each". */
    const char *app_name;
    char        item[APP_LIST_ITEM_MAX + 1];
    bool        network_failed;
    bool        answer_complete; /* read to the end and delivered without a transport error */
} request_t;
