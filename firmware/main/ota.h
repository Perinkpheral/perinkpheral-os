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

/* Updates are written by the separate recovery firmware. Failed probation returns to
 * recovery, which stays selected until another upload or a physical retry. */

/* Starts probation of a freshly installed image, if this is one.
 * network_stored: Wi-Fi settings exist to connect with. */
void ota_start(bool network_stored);

bool ota_is_on_probation(void);

/* Selects recovery durably; the caller then restarts in an orderly way.
 * An update keeps its preparation screen until the upload arrives. */
const char *ota_enter_recovery(bool update);

#ifdef __cplusplus
}
#endif
