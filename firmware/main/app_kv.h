/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "app_manifest.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The applications' key-value stores: a partition of their own (`appkv`), so that
 * nothing an application keeps can crowd the host's settings. Each application has
 * a namespace "a.<name>". A removed application keeps its store until the
 * partition is full; then the stores left behind go first. */

/* Opens the partition. Once, after the host's settings are open. */
void app_kv_start(void);

/* Factory reset: erases every store, before anything is open. */
void app_kv_erase_all(void);

/* The results are those of kv_get and kv_set in host_api.h. */
int32_t app_kv_get(const char *app_name, const char *key, void *value, int32_t capacity);

/* As app_kv_get(), but a manifest setting with nothing stored reads as its
 * "default": what an application and its request templates see. Not for the device
 * page, which distinguishes a stored value from a default. */
int32_t app_kv_get_or_default(const char *app_name, const char *key, void *value, int32_t capacity);

/* What the store holds under a setting's key, for app_manifest_unset_settings(): an
 * APP_SETTING_* of app_manifest.h. `context` is the application's name. */
int app_kv_setting_state(void *context, const char *key);

/* value_length 0 removes the key. */
int32_t app_kv_set(const char *app_name, const char *key, const void *value, int32_t value_length);

/* A form value, including an explicit empty value that overrides a default. */
int32_t app_kv_set_setting(const char *app_name, const char *key, const char *value);

/* The interval an application set for one of its polls with poll_set_interval(),
 * persisted across restarts; 0: none set, the manifest's or its setting's applies.
 * Setting 0 removes it; returns false when the commit fails. */
uint32_t app_kv_poll_pace(const char *app_name, int poll);
bool     app_kv_set_poll_pace(const char *app_name, int poll, uint32_t every_s);

/* The id of the version of an application that last ran on the device, to
 * distinguish an installation from an update; 0: none (new or removed). Reads leave *id unchanged
 * on failure; writes report commit failure. */
bool app_kv_run_id(const char *app_name, uint32_t *id);
bool app_kv_set_run_id(const char *app_name, uint32_t id);

/* The application is removed: the host keeps nothing for it. Its paces go, and
 * installed again it is new again, whatever its store kept. */
void app_kv_remove_host_record(const char *app_name);

/* Names of applications that are not on the device and left a store behind, which
 * would come back with their settings. Returns how many. */
int app_kv_orphaned(char names[][APP_NAME_MAX + 1], int capacity);

/* Erases everything the application stored; called on its removal. */
void app_kv_erase(const char *app_name);

/* Bytes of the stores' partition no value takes yet. */
size_t app_kv_free_bytes(void);

#ifdef __cplusplus
}
#endif
