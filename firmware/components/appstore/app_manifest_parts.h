/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

/* What the parts of the manifest reader take from one another: the
 * parsing (app_manifest.c), the settings (app_manifest_settings.c), the
 * hosts (app_manifest_hosts.c) and the text rules (manifest_text.c).
 * Private to the component; the contract with the rest of the firmware is
 * app_manifest.h. */

#include <stdbool.h>
#include <stddef.h>

#include "json_tree.h"

bool manifest_starts_with(const char *text, const char *prefix);
/* A string of min_length to max_length bytes. */
bool manifest_is_text_of(const json_t *item, size_t min_length, size_t max_length);
/* Text a person reads: counted in characters, twice that in bytes. */
bool manifest_is_words_of(const json_t *item, size_t min_characters, size_t max_characters);

/* Whether the declared settings are valid as a whole. */
bool manifest_settings_are_valid(const json_t *settings);
/* The type of the setting under `key` when it is an address of the user's
 * own server or link, else -1. */
int manifest_address_setting(const json_t *settings, const char *key, size_t key_length);

/* An address a `url` setting may hold: a scheme, a host and maybe a port. */
bool manifest_is_server_value(const char *value);
/* A whole http or https address a `link` setting may hold. */
bool manifest_is_link_value(const char *value);
