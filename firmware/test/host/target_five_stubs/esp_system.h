// SPDX-License-Identifier: MIT
#pragma once
#include "esp_err.h"
#define ESP_RST_SW 3
int  esp_reset_reason(void);
void esp_restart(void);
