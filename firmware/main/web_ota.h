/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stddef.h>

#include "web_util.h"

/* The firmware routes: entering recovery for an upload. Registered by web_server.c. */
extern const web_route_t WEB_OTA_ROUTES[];
extern const size_t      WEB_OTA_ROUTE_COUNT;
