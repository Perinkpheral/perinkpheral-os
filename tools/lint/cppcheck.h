/*
 * SPDX-License-Identifier: MIT
 *
 * Included before every file cppcheck reads: GCC syntax it does not parse.
 */
#define asm(label)
/* sdkconfig.h of the firmware build: updates require the bootloader's rollback. */
#define CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE 1
