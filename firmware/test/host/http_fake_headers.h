// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <string.h>
#include "esp_err.h"

/* ESP-IDF esp_http_server.h and httpd_txrx.c: additional response headers,
 * including duplicate names, consume slots. CR/LF is refused in either part. */
#ifndef ESP_ERR_HTTPD_RESP_HDR
#define ESP_ERR_HTTPD_RESP_HDR 0xb005
#endif
typedef struct {
    size_t count, capacity;
} http_fake_headers_t;
static inline esp_err_t http_fake_add_header(http_fake_headers_t *headers, const char *key, const char *value)
{
    if (key == NULL || value == NULL || strpbrk(key, "\r\n") != NULL || strpbrk(value, "\r\n") != NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (headers->count >= headers->capacity) {
        return ESP_ERR_HTTPD_RESP_HDR;
    }
    headers->count++;
    return ESP_OK;
}
