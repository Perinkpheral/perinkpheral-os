/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "unicode.h"

#define HIGH_SURROGATE_FIRST 0xD800
#define HIGH_SURROGATE_LAST  0xDBFF
#define LOW_SURROGATE_FIRST  0xDC00
#define LOW_SURROGATE_LAST   0xDFFF
#define SUPPLEMENTARY_FIRST  0x10000
#define SURROGATE_BITS       10

int unicode_hex_digit(int character)
{
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    if (character >= 'a' && character <= 'f') {
        return character - 'a' + 10;
    }
    if (character >= 'A' && character <= 'F') {
        return character - 'A' + 10;
    }
    return -1;
}

bool unicode_is_high_surrogate(uint32_t unit)
{
    return unit >= HIGH_SURROGATE_FIRST && unit <= HIGH_SURROGATE_LAST;
}

bool unicode_is_low_surrogate(uint32_t unit)
{
    return unit >= LOW_SURROGATE_FIRST && unit <= LOW_SURROGATE_LAST;
}

uint32_t unicode_join_surrogates(uint32_t high, uint32_t low)
{
    return SUPPLEMENTARY_FIRST + ((high - HIGH_SURROGATE_FIRST) << SURROGATE_BITS) +
           (low - LOW_SURROGATE_FIRST);
}

size_t unicode_utf8(uint32_t code, char out[UNICODE_UTF8_MAX])
{
    if (code < 0x80) {
        out[0] = (char)code;
        return 1;
    }
    if (code < 0x800) {
        out[0] = (char)(0xC0 | (code >> 6));
        out[1] = (char)(0x80 | (code & 0x3F));
        return 2;
    }
    if (code < 0x10000) {
        out[0] = (char)(0xE0 | (code >> 12));
        out[1] = (char)(0x80 | ((code >> 6) & 0x3F));
        out[2] = (char)(0x80 | (code & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (code >> 18));
    out[1] = (char)(0x80 | ((code >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((code >> 6) & 0x3F));
    out[3] = (char)(0x80 | (code & 0x3F));
    return 4;
}
