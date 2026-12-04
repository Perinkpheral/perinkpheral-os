/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#pragma once

#include <stdbool.h>

/* mbedTLS's own numbers, without sign, for a certificate that did not pass:
 * MBEDTLS_ERR_X509_CERT_VERIFY_FAILED and MBEDTLS_ERR_X509_FATAL_ERROR. */
#define X509_VERIFY_FAILED  0x2700
#define X509_NO_ROOT_FOR_IT 0x3000

/* TLS codes are the absolute values reported by mbedTLS. Allocation failures take precedence over
 * connectivity; callers check them first. */
bool poll_transport_needs_memory(int tls_code, int socket_error);
int  poll_transport_failure(int tls_code, int certificate_flags, int socket_error, bool online,
                            bool timed_out);
bool poll_transport_is_redirect(int http_status);
bool poll_redirect_needs_authorization(bool only_listed_hosts, const char *url, const char *next_url);

/* A finished answer's transport and delivery facts, independent of ESP-IDF. */
typedef struct {
    int  method;
    bool complete;
    bool delivered;
    bool transport_error;
    bool redirected;
    bool persistent;
    bool online;
} poll_connection_result_t;

bool poll_connection_may_keep(const poll_connection_result_t *result);
bool poll_connection_may_reuse(const char *kept_app, const char *kept_url, const char *app, int method,
                               const char *url);
