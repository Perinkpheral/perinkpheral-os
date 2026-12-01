/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 */
#include "poll_transport.h"
#include "app_manifest.h"
#include "host_api.h"
#include "tinytest.h"

#include <errno.h>

int main(void)
{
    const int allocation_errors[] = { 0x7F00, 0x2880, 0x3F80, 0x1180, 0x6180,
                                      0x5180, 0x4D80, 0x3400, 0x0010, 0x006A };
    for (size_t i = 0; i < sizeof allocation_errors / sizeof *allocation_errors; i++) {
        CHECK(poll_transport_needs_memory(allocation_errors[i], 0));
    }
    CHECK(poll_transport_needs_memory(0x2710, 0)); /* Combined certificate/allocation error. */
    CHECK(poll_transport_needs_memory(0, ENOMEM));
    CHECK(poll_transport_needs_memory(0, ENOBUFS));
    CHECK(!poll_transport_needs_memory(X509_VERIFY_FAILED, EAGAIN));
    CHECK(poll_transport_failure(X509_VERIFY_FAILED, 1, EAGAIN, false, true) == HOST_FAILED_NO_NETWORK);
    CHECK(poll_transport_failure(X509_VERIFY_FAILED, 0, EAGAIN, true, true) == HOST_FAILED_NOT_TRUSTED);
    CHECK(poll_transport_failure(X509_NO_ROOT_FOR_IT, 0, 0, true, false) == HOST_FAILED_NOT_TRUSTED);
    CHECK(poll_transport_failure(0, 1, 0, true, false) == HOST_FAILED_NOT_TRUSTED);
    CHECK(poll_transport_failure(0, 0, EAGAIN, true, false) == HOST_FAILED_TIMEOUT);
    CHECK(poll_transport_failure(0, 0, ETIMEDOUT, true, false) == HOST_FAILED_TIMEOUT);
    CHECK(poll_transport_failure(0, 0, 0, true, true) == HOST_FAILED_TIMEOUT);
    CHECK(poll_transport_failure(0, 0, ECONNRESET, true, false) == HOST_FAILED_NO_ANSWER);
    const struct {
        int  status;
        bool redirects;
    } statuses[] = {
        { 200, false }, { 299, false }, { 300, false }, { 301, true },  { 302, true },
        { 303, true },  { 304, false }, { 305, false }, { 306, false }, { 307, true },
        { 308, true },  { 309, false }, { 400, false }, { 429, false }, { 500, false },
    };
    for (size_t i = 0; i < sizeof statuses / sizeof *statuses; i++) {
        CHECK(poll_transport_is_redirect(statuses[i].status) == statuses[i].redirects);
    }
    CHECK(!poll_redirect_needs_authorization(false, "https://one.test", "https://two.test"));
    CHECK(!poll_redirect_needs_authorization(true, "https://one.test", "http://one.test"));
    CHECK(!poll_redirect_needs_authorization(true, "http://one.test:8080/a", "http://one.test:8080/b"));
    CHECK(poll_redirect_needs_authorization(true, "http://one.test:8080", "http://one.test:8081"));
    CHECK(poll_redirect_needs_authorization(true, "https://one.test", "https://two.test"));
    /* Header policy already belongs to the pure manifest module. */
    CHECK(!app_manifest_redirect_keeps_headers("https://one.test", "http://one.test", true));
    CHECK(!app_manifest_redirect_keeps_headers("https://one.test", "https://two.test", true));
    CHECK(app_manifest_redirect_keeps_headers("http://one.test", "https://one.test", false));
    REPORT();
}
