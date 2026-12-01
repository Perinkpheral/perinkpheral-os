/* SPDX-License-Identifier: MIT */
#pragma once

int power_fake_rcc_enter(void);
int power_fake_rcc_exit(void);
#define PERIPH_RCC_ATOMIC()                                                                                  \
    for (int power_rcc_scope = power_fake_rcc_enter(); power_rcc_scope;                                      \
         power_rcc_scope = power_fake_rcc_exit())
