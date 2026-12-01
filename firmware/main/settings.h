/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdint.h>

#include "esp_err.h"
#include "appconf.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The only module that touches the host's own settings in NVS (an application's store is
 * app_kv.c). */
void settings_nvs_init(void);

/* Host record per installed application, kept in the host's own NVS rather than the
 * application's store, which the application may fill to its promised size. */
#define SETTINGS_APP_POLLS 4
typedef struct {
    uint32_t seen;                     /* id of the version that last ran; 0: none */
    uint32_t pace[SETTINGS_APP_POLLS]; /* seconds a poll asked for; 0: the manifest's */
} settings_app_record_t;

/* Zero when nothing is kept; false on a read failure or malformed record. */
bool settings_load_app_record(const char *app_name, settings_app_record_t *record);
/* False if reading or writing the record fails; an unchanged record is kept. */
bool settings_save_app_record(const char *app_name, const settings_app_record_t *record);
/* Deletes the record. */
void settings_remove_app_record(const char *app_name);

/* Last automatic catalog attempt, UTC seconds; zero before the first. */
uint32_t settings_load_app_update_time(void);
bool     settings_save_app_update_time(uint32_t seconds);

/* This module owns the host's settings; they change only in the main event loop and
 * everyone else reads a copy.
 *
 * Loads the stored settings (defaults when none or invalid) as the settings in effect.
 * Call once, before anything reads them. */
void settings_start(const char device_id[APPCONF_DEVICE_ID_SIZE]);

/* Copies the current settings whole. Any task, never blocks. A reader overtaken by a
 * change copies again, so the copy was always in effect, though maybe not the newest. */
void settings_read(appconf_t *copy);

typedef enum {
    SETTINGS_CHANGED,
    SETTINGS_INVALID,    /* `problem` says what is wrong */
    SETTINGS_NOT_STORED, /* the storage failed: nothing changed */
} settings_outcome_t;

/* Validates and stores `wanted`, all or nothing, and notifies the watchers. Main event
 * loop only (events_call() from elsewhere). `needs_restart` may be NULL; it is set when
 * something changed that applies at start: the name, the time server, the network. */
settings_outcome_t settings_change(const appconf_t *wanted, char *problem, size_t problem_size,
                                   bool *needs_restart);

/* Sets one setting by key (appconf_fields()) from text, as the page and the system API
 * do. The network is not set this way. Main event loop only. */
settings_outcome_t settings_set(const char *key, size_t key_length, const char *value, char *problem,
                                size_t problem_size, bool *needs_restart);

/* Watcher of the settings (clock, panel, power profile, header): called in the main
 * event loop after every change with the settings before and after, in registration
 * order. Register before the main event loop runs. */
typedef void (*settings_watch_fn)(const appconf_t *before, const appconf_t *now);
void settings_watch(settings_watch_fn watcher);

/* The application last on the screen, to return to after a restart. name_size is at
 * least 16; the name is empty when there was none. Saving the stored name writes
 * nothing. */
void settings_load_last_app(char *name, size_t name_size);
void settings_save_last_app(const char *name);

/* Catalog addresses, one per line (see catalog.h). Only the web server reads and writes
 * them, one request at a time; the main event loop never does. Loading returns the
 * official one first, then the user's; saving takes only the added ones.
 * sources_size is at least CATALOG_SOURCES_TEXT_MAX. */
void settings_load_sources(char *sources, size_t sources_size);

/* The user's menu order, names one per line (menu_order.h); empty when none was set.
 * order_size is at least MENU_ORDER_MAX. */
void      settings_load_menu_order(char *order, size_t order_size);
esp_err_t settings_save_menu_order(const char *order);
esp_err_t settings_save_sources(const char *added_sources);

#ifdef __cplusplus
}
#endif
