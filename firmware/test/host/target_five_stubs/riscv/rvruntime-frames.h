// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
typedef struct {
    uint32_t mepc, ra, sp, mcause;
} RvExcFrame;
