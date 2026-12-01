/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stddef.h>

#include "web_util.h"

/* Device routes: status, log, settings, Wi-Fi, time, restart, reset. Registered by
 * web_server.c. */
extern const web_route_t WEB_DEVICE_ROUTES[];
extern const size_t      WEB_DEVICE_ROUTE_COUNT;
