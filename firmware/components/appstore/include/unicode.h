/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

/* What the JSON readers share of Unicode: a \uXXXX escape's digits, its surrogate pairs and the
 * UTF-8 of the character. Pure. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UNICODE_UTF8_MAX 4 /* bytes of the longest character */

/* 0-15 for a hexadecimal digit of either case, -1 for anything else. */
int unicode_hex_digit(int character);

bool unicode_is_high_surrogate(uint32_t unit);
bool unicode_is_low_surrogate(uint32_t unit);
/* The character a high and a low surrogate stand for together. */
uint32_t unicode_join_surrogates(uint32_t high, uint32_t low);

/* Writes the UTF-8 of `code` into `out` and returns how many bytes it took. */
size_t unicode_utf8(uint32_t code, char out[UNICODE_UTF8_MAX]);
