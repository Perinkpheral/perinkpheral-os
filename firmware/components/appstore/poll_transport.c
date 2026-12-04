/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "poll_transport.h"

#include <errno.h>
#include <string.h>
#include "app_manifest.h"
#include "host_api.h"

bool poll_transport_is_redirect(int http_status)
{
    return http_status == 301 || http_status == 302 || http_status == 303 || http_status == 307 ||
           http_status == 308;
}

bool poll_redirect_needs_authorization(bool only_listed_hosts, const char *url, const char *next_url)
{
    return only_listed_hosts && !app_manifest_is_same_host(url, next_url);
}

/* mbedTLS can add a low-level error to a high-level one. An allocation failure in either layer is
 * local pressure, not a lost connection. */
#define TLS_HIGH_ERROR_MASK 0x7F80
#define TLS_LOW_ERROR_MASK  0x007F
#define SSL_ALLOC_FAILED    0x7F00
#define X509_ALLOC_FAILED   0x2880
#define PK_ALLOC_FAILED     0x3F80
#define PEM_ALLOC_FAILED    0x1180
#define CIPHER_ALLOC_FAILED 0x6180
#define MD_ALLOC_FAILED     0x5180
#define ECP_ALLOC_FAILED    0x4D80
#define DHM_ALLOC_FAILED    0x3400
#define MPI_ALLOC_FAILED    0x0010
#define ASN1_ALLOC_FAILED   0x006A

static bool tls_needs_memory(int tls_code)
{
    int low_error = tls_code & TLS_LOW_ERROR_MASK;
    if (low_error == MPI_ALLOC_FAILED || low_error == ASN1_ALLOC_FAILED) {
        return true;
    }
    switch (tls_code & TLS_HIGH_ERROR_MASK) {
    case SSL_ALLOC_FAILED:
    case X509_ALLOC_FAILED:
    case PK_ALLOC_FAILED:
    case PEM_ALLOC_FAILED:
    case CIPHER_ALLOC_FAILED:
    case MD_ALLOC_FAILED:
    case ECP_ALLOC_FAILED:
    case DHM_ALLOC_FAILED:
        return true;
    default:
        return false;
    }
}

bool poll_transport_needs_memory(int tls_code, int socket_error)
{
    return socket_error == ENOMEM || socket_error == ENOBUFS || tls_needs_memory(tls_code);
}

int poll_transport_failure(int tls_code, int certificate_flags, int socket_error, bool online, bool timed_out)
{
    if (!online) {
        return HOST_FAILED_NO_NETWORK;
    }
    /* The certificate the server showed was checked and not accepted: the flags say what was
     * wrong with it, and the set of roots reports "fatal" when none of them signed it. Any other
     * failed handshake is a server that does not speak what the device does: no answer. */
    if (certificate_flags != 0 || tls_code == X509_VERIFY_FAILED || tls_code == X509_NO_ROOT_FOR_IT) {
        return HOST_FAILED_NOT_TRUSTED;
    }
    if (timed_out || socket_error == EAGAIN || socket_error == ETIMEDOUT) {
        return HOST_FAILED_TIMEOUT;
    }
    return HOST_FAILED_NO_ANSWER;
}

bool poll_connection_may_keep(const poll_connection_result_t *result)
{
    return result->method == HOST_HTTP_GET && result->complete && result->delivered &&
           !result->transport_error && !result->redirected && result->persistent && result->online;
}

bool poll_connection_may_reuse(const char *kept_app, const char *kept_url, const char *app, int method,
                               const char *url)
{
    return method == HOST_HTTP_GET && strcmp(kept_app, app) == 0 &&
           app_manifest_is_same_origin(kept_url, url);
}
