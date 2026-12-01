/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app.h"

/* Module the contract's calls are imported from. */
#define HOST_MODULE "host"

/* Whether the host offers this import to an application with these grants. */
typedef bool (*wasm_import_offered_fn)(const uint8_t *module_name, uint32_t module_length,
                                       const uint8_t *field_name, uint32_t field_length, unsigned grants);

/* APP_OK; APP_ERR_OTHER_API for a host call this host does not have; APP_ERR_BAD_MODULE for
 * anything else wrong with the bytes. */
app_load_result_t wasm_check_module(const uint8_t *wasm, size_t wasm_size, unsigned grants,
                                    wasm_import_offered_fn is_offered);
