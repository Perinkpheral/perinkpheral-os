// SPDX-License-Identifier: MIT
#pragma once
/* ESP32-C6 instruction range; the fixture exposes 512 four-byte RAM words. */
#define SOC_IROM_LOW  0x42000000u
#define SOC_IROM_HIGH 0x42800000u
#define SOC_DRAM_LOW  0x40800000u
#define SOC_DRAM_HIGH (SOC_DRAM_LOW + 512 * 4)
