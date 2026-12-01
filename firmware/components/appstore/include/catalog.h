/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Application sources. A source is the URL of a folder made by tools/catalog: `catalog.json` in
 * it lists the applications, each in a folder of its own beside it. The device keeps a few
 * sources, like a sources.list; their indexes are the only list of available applications.
 * Pure, host-tested. */

#define CATALOG_SOURCES_MAX      4
#define CATALOG_SOURCE_URL_MAX   127
/* All of them as one text, a line each: how they are stored. */
#define CATALOG_SOURCES_TEXT_MAX (CATALOG_SOURCES_MAX * (CATALOG_SOURCE_URL_MAX + 1))
#define CATALOG_URL_MAX          255
#define CATALOG_INDEX_FILE       "catalog.json"
/* At most this many applications on a device: as many full stores as the stores' partition
 * holds (main/flash_budget.c). The other needs of an install (space for its code, its files and
 * the files promised to the applications that write) are checked at install time. */
#define CATALOG_INSTALLED_MAX    24
/* What an application is made of at most: the module, the manifest and its data files. */
#define CATALOG_APP_FILES_MAX    8

/* The official applications: always the first source, not removable by the user. What a device
 * stores is the sources added to it. */
#define CATALOG_OFFICIAL_SOURCE                                                                              \
    "https://raw.githubusercontent.com/Perinkpheral/perinkpheral-apps/HEAD/catalog"
#define CATALOG_ADDED_SOURCES_MAX (CATALOG_SOURCES_MAX - 1)

/* True for a few lines, each an https address in printable ASCII of at most CATALOG_SOURCE_URL_MAX;
 * an empty text is "no sources". */
bool catalog_sources_are_valid(const char *sources);

/* Legacy packages may omit the author. The project name belongs only to packages downloaded from
 * the fixed official source. */
bool catalog_author_is_allowed(const char *author, int source_index);

/* How many sources the text holds. */
int catalog_source_count(const char *sources);

/* Source number `index`, without a slash at its end; false when there is no such source or it does
 * not fit. */
bool catalog_source_at(const char *sources, int index, char *source, size_t source_size);

/* The address of a file of an application in a source, or of the index when `app` is NULL. False
 * when it does not fit. */
bool catalog_url(const char *source, const char *app, const char *file, char *url, size_t url_size);

#ifdef __cplusplus
}
#endif
