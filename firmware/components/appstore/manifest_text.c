/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
/* The text rules every part of a manifest shares. */
#include "app_manifest.h"
#include "app_manifest_parts.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "json_tree.h"
#include "host_api.h"
#include "units.h"
bool manifest_starts_with(const char *text, const char *prefix)
{
    return strncmp(text, prefix, strlen(prefix)) == 0;
}

bool manifest_is_text_of(const json_t *item, size_t min_length, size_t max_length)
{
    return json_is_string(item) && strlen(item->text) >= min_length && strlen(item->text) <= max_length;
}

/* A text a person reads: so many characters at most, and no more bytes than two-byte letters would
 * take. */
bool manifest_is_words_of(const json_t *item, size_t min_characters, size_t max_characters)
{
    if (!json_is_string(item)) {
        return false;
    }
    size_t characters = 0;
    for (const char *at = item->text; *at != '\0'; at++) {
        characters += ((unsigned char)*at & 0xC0) != 0x80;
    }
    return characters >= min_characters && characters <= max_characters &&
           strlen(item->text) <= max_characters * MANIFEST_TEXT_BYTES_PER_CHARACTER;
}
