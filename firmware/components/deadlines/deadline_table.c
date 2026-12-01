/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "deadline_table.h"

#include <stddef.h>

#define DEADLINE_ENTRY_SET              1u
#define DEADLINE_ENTRY_MOVES_WITH_CLOCK 2u /* relative deadline */

static bool is_set(const deadline_t *entry)
{
    return (entry->flags & DEADLINE_ENTRY_SET) != 0;
}

static deadline_id_t id_of(const deadline_t *entry)
{
    return (deadline_id_t){ .kind = entry->kind, .owner = entry->owner, .number = entry->number };
}

static bool fits(deadline_id_t id)
{
    return id.kind >= 0 && id.kind <= UINT8_MAX && id.number >= INT16_MIN && id.number <= INT16_MAX;
}

void deadline_table_init(deadline_table_t *table)
{
    for (int i = 0; i < DEADLINES_MAX; i++) {
        table->entries[i].flags = 0;
    }
    table->next_order = 0;
}

static bool is_same(const deadline_t *entry, deadline_id_t id)
{
    return entry->kind == id.kind && entry->owner == id.owner && entry->number == id.number;
}

static deadline_t *find(deadline_table_t *table, deadline_id_t id)
{
    for (int i = 0; i < DEADLINES_MAX; i++) {
        if (is_set(&table->entries[i]) && is_same(&table->entries[i], id)) {
            return &table->entries[i];
        }
    }
    return NULL;
}

bool deadline_table_set(deadline_table_t *table, deadline_id_t id, int64_t at_ms, bool moves_with_clock)
{
    if (!fits(id)) {
        return false;
    }
    deadline_t *entry = find(table, id);
    for (int i = 0; entry == NULL && i < DEADLINES_MAX; i++) {
        if (!is_set(&table->entries[i])) {
            entry = &table->entries[i];
        }
    }
    if (entry == NULL) {
        return false;
    }
    entry->flags = DEADLINE_ENTRY_SET | (moves_with_clock ? DEADLINE_ENTRY_MOVES_WITH_CLOCK : 0u);
    entry->kind = (uint8_t)id.kind;
    entry->owner = id.owner;
    entry->number = (int16_t)id.number;
    entry->at_ms = at_ms;
    entry->order = table->next_order++;
    return true;
}

void deadline_table_cancel(deadline_table_t *table, deadline_id_t id)
{
    deadline_t *entry = find(table, id);
    if (entry != NULL) {
        entry->flags = 0;
    }
}

void deadline_table_keep_only(deadline_table_t *table, int kind, const uint32_t *owners, int owner_count)
{
    for (int i = 0; i < DEADLINES_MAX; i++) {
        deadline_t *entry = &table->entries[i];
        if (!is_set(entry) || entry->kind != kind) {
            continue;
        }
        bool is_kept = false;
        for (int owner = 0; owner < owner_count && !is_kept; owner++) {
            is_kept = owners[owner] == entry->owner;
        }
        if (!is_kept) {
            entry->flags = 0;
        }
    }
}

/* The deadline that comes first: the earliest; of two for the same moment, the one set first. */
static const deadline_t *first(const deadline_table_t *table)
{
    const deadline_t *earliest = NULL;
    for (int i = 0; i < DEADLINES_MAX; i++) {
        const deadline_t *entry = &table->entries[i];
        if (!is_set(entry)) {
            continue;
        }
        if (earliest == NULL || entry->at_ms < earliest->at_ms ||
            (entry->at_ms == earliest->at_ms && entry->order < earliest->order)) {
            earliest = entry;
        }
    }
    return earliest;
}

bool deadline_table_take_due(deadline_table_t *table, int64_t now_ms, deadline_id_t *id)
{
    const deadline_t *earliest = first(table);
    if (earliest == NULL || earliest->at_ms > now_ms) {
        return false;
    }
    *id = id_of(earliest);
    table->entries[earliest - table->entries].flags = 0;
    return true;
}

int64_t deadline_table_nearest(const deadline_table_t *table)
{
    const deadline_t *earliest = first(table);
    return earliest != NULL ? earliest->at_ms : DEADLINE_NONE;
}

int64_t deadline_table_when(const deadline_table_t *table, deadline_id_t id)
{
    const deadline_t *entry = find((deadline_table_t *)table, id);
    return entry != NULL ? entry->at_ms : DEADLINE_NONE;
}

void deadline_table_clock_moved(deadline_table_t *table, int64_t delta_ms)
{
    for (int i = 0; i < DEADLINES_MAX; i++) {
        deadline_t *entry = &table->entries[i];
        if (is_set(entry) && (entry->flags & DEADLINE_ENTRY_MOVES_WITH_CLOCK) != 0) {
            entry->at_ms += delta_ms;
        }
    }
}
