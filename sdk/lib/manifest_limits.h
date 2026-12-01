/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * Manifest limits. The single definition: Perinkpheral OS validates manifests
 * against these values, and tools/perinkpheral parses this file to apply the
 * same checks at build time. For that reason every value is a plain
 * number or a product of numbers, one definition per line.
 */
#pragma once

/* The name is the application folder, the catalog key and, with a prefix,
 * the namespace of the store. The store namespace sets the limit. */
#define MANIFEST_NAME_MAX                 13
/* User-visible text has separate character and byte limits.
 * The byte limit is twice the character limit. */
#define MANIFEST_TEXT_BYTES_PER_CHARACTER 2
#define MANIFEST_TITLE_MAX                23
#define MANIFEST_DESCRIPTION_MAX          95 /* one-line description shown by the catalog */
#define MANIFEST_VERSION_MAX              15
#define MANIFEST_AUTHOR_MAX               63 /* UTF-8 bytes */

/* Polls. */
#define MANIFEST_POLLS_MAX        4
#define MANIFEST_POLL_EVERY_MIN_S 10
#define MANIFEST_POLL_EVERY_MAX_S (24 * 60 * 60)
#define MANIFEST_POLL_BODY_MAX    1024 /* template and expanded text, in bytes */
#define MANIFEST_URL_MAX          511  /* fits a secret calendar address */
#define MANIFEST_HEADERS_MAX      4
#define MANIFEST_HEADER_NAME_MAX  31
#define MANIFEST_HEADER_VALUE_MAX 255 /* fits "Bearer " and a 200-character token */
#define MANIFEST_PICK_PATHS_MAX   16
#define MANIFEST_PICK_PATH_MAX    63

/* Icon: number of rows, and of characters per row. */
#define MANIFEST_ICON_CELLS 11

/* Hosts allowed for requests from code. */
#define MANIFEST_HOSTS_MAX 4
#define MANIFEST_HOST_MAX  63

/* Settings. */
#define MANIFEST_SETTINGS_MAX 12 /* four places ask for three settings each: a name and its two numbers */
#define HOST_SINCE_SETTINGS_TWELVE "0.2.3" /* more than eight settings: older firmware refuses the manifest */
#define MANIFEST_SETTING_KEY_MAX   15      /* a store key */
#define MANIFEST_SETTING_TITLE_MAX 31
#define MANIFEST_SETTING_HELP_MAX  95
#define MANIFEST_SETTING_VALUE_MAX 255
#define MANIFEST_SETTING_OPTIONS_MAX 8
#define MANIFEST_SETTING_OPTION_MAX  23
#define MANIFEST_LIST_ITEM_MAX       63
/* "prefix" of a poll over a list: the items it takes begin with it. */
#define MANIFEST_EACH_PREFIX_MAX     15

/* Module size. On the device a module takes whole 4 KB sectors of the
 * code partition. Code that actually runs is limited further by the
 * interpreter memory: about four bytes per byte of code. */
#define MANIFEST_MODULE_MAX_BYTES (48 * 1024)

/* File name length, the total size of the files of a package, and of all
 * files of an application that writes them ("writes_files"), its
 * package's included. Counted as stored on the device: every file is
 * rounded up to whole blocks. The space of an application that writes is
 * reserved for it from the moment it is installed. */
#define MANIFEST_FILE_NAME_MAX          23
#define MANIFEST_FILES_MAX_BYTES        (64 * 1024)
#define MANIFEST_FILES_WRITER_MAX_BYTES (32 * 1024)
#define MANIFEST_FILE_BLOCK_BYTES       4096

/* Certificate authorities an application trusts beside the browsers' set,
 * for its own requests only ("certificates"): files of its package, each a
 * root in PEM or DER. */
#define MANIFEST_CERTIFICATES_MAX      2
#define MANIFEST_CERTIFICATE_MAX_BYTES 4096

/* Perinkpheral OS temporarily loads this table into its own memory
 * when loading an application's translation. */
#define MANIFEST_STRINGS_MAX_BYTES (8 * 1024)
