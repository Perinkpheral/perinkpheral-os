/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Seeed Studio XIAO ESP32-C6. Pins on the header are configured by the modules that use them
 * (Kconfig); this lists the driven pins that are not on the header. GPIO9 (BOOT, strapping) and
 * GPIO15 (user LED) are not driven. */

#define BOARD_GPIO_RF_SWITCH 3  /* low enables the antenna switch */
#define BOARD_GPIO_RF_SELECT 14 /* low: ceramic antenna, high: U.FL */

/* Radio stability experiment; see docs/testing/stability.md. */
#define BOARD_WIFI_TX_POWER_DBM 15

/* Selects the antenna chosen in menuconfig. Call before Wi-Fi. */
void board_init(void);

#ifdef __cplusplus
}
#endif
