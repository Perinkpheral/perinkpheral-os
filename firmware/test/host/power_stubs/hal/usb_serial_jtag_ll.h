/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdbool.h>
typedef struct {
    bool dp_pu;
    bool dp_pd;
    bool dm_pu;
    bool dm_pd;
} usb_serial_jtag_pull_override_vals_t;
void usb_serial_jtag_ll_enable_bus_clock(bool enabled);
void usb_serial_jtag_ll_phy_enable_pad(bool enabled);
void usb_serial_jtag_ll_phy_enable_pull_override(const usb_serial_jtag_pull_override_vals_t *values);
void usb_serial_jtag_ll_phy_disable_pull_override(void);
