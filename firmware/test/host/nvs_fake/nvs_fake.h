/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * Control of the in-memory NVS of nvs_fake.c. As ESP-IDF's, a set is visible and kept at
 * once; nvs_commit() only counts. Failures are injected per operation.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "nvs.h"

typedef struct {
    esp_err_t   init;             /* nvs_flash_init() and nvs_flash_init_partition(), until erased */
    esp_err_t   open;             /* every nvs_open() */
    bool        iterator_alloc;   /* nvs_entry_find allocation fails */
    esp_err_t   erase_key;        /* nvs_erase_key() */
    esp_err_t   erase_all;        /* nvs_erase_all() */
    esp_err_t   commit;           /* every nvs_commit() */
    int         sets_before_full; /* < 0: never; else sets that succeed before NOT_ENOUGH_SPACE */
    const char *corrupt_key;      /* nvs_get_str() of it fills the buffer, then fails (bad CRC) */
    int         capacity;         /* entries the partition holds; 0: as many as the fake has */
} nvs_fake_faults_t;

extern nvs_fake_faults_t nvs_fake_faults;

/* An empty flash, no faults, counters at 0. */
void nvs_fake_reset(void);

/* Writes (sets and erases) and commits since the reset. */
int nvs_fake_writes(void);
int nvs_fake_commits(void);
/* Handles open now: every open must be closed. */
int nvs_fake_open_handles(void);
int nvs_fake_iterator_failures(void);

/* Stores a value of a type as an older firmware would have. */
void nvs_fake_put_u8(const char *partition, const char *namespace_name, const char *key, uint8_t value);
void nvs_fake_put_blob(const char *partition, const char *namespace_name, const char *key, const void *value,
                       size_t length);
/* Whether the key holds a value of any type. */
bool nvs_fake_has(const char *partition, const char *namespace_name, const char *key);
