/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

/* Units, where one is turned into another. */

#define US_PER_MS          1000
#define US_PER_SECOND      1000000
#define MS_PER_SECOND      1000
#define SECONDS_PER_MINUTE 60
#define SECONDS_PER_HOUR   3600
#define SECONDS_PER_DAY    86400
#define MS_PER_MINUTE      (SECONDS_PER_MINUTE * MS_PER_SECOND)

#define BITS_PER_BYTE 8

/* Bytes for a decimal number: digits, sign and terminator. */
#define INT32_TEXT_BYTES 12 /* "-2147483648" */
#define INT64_TEXT_BYTES 21 /* "-9223372036854775808" */
#define KB               1024
