// SPDX-License-Identifier: MIT
#include <string.h>
#include "tinytest.h"
#include "nvs_fake.h"
#include "http_fake_headers.h"

static void readonly_store(void)
{
    nvs_fake_reset();
    nvs_fake_put_blob("appkv", "a.fixture", "token", "retained-secret", 15);
    nvs_handle_t handle;
    CHECK(nvs_open_from_partition("appkv", "a.fixture", NVS_READONLY, &handle) == ESP_OK);
    /* ESP-IDF nvs.h: erase operations require a read/write handle and leave
     * the existing value intact when refused. This checks the fake itself. */
    CHECK(nvs_erase_key(handle, "token") == ESP_ERR_NVS_READ_ONLY);
    CHECK(nvs_erase_all(handle) == ESP_ERR_NVS_READ_ONLY);
    char   bytes[32] = "";
    size_t size = sizeof bytes;
    CHECK(nvs_get_blob(handle, "token", bytes, &size) == ESP_OK);
    CHECK(size == 15 && memcmp(bytes, "retained-secret", 15) == 0);
    nvs_close(handle);
    CHECK(nvs_fake_open_handles() == 0);
    nvs_fake_reset();
}

static void response_headers(void)
{
    /* ESP-IDF httpd_resp_set_hdr: reject CR/LF in either field, and count
     * every additional header (even duplicate names) against server capacity. */
    http_fake_headers_t headers = { .capacity = 8 };
    CHECK(http_fake_add_header(&headers, NULL, "value") == ESP_ERR_INVALID_ARG);
    CHECK(http_fake_add_header(&headers, "Key", NULL) == ESP_ERR_INVALID_ARG);
    CHECK(http_fake_add_header(&headers, "Key\r", "value") == ESP_ERR_INVALID_ARG);
    CHECK(http_fake_add_header(&headers, "Key\n", "value") == ESP_ERR_INVALID_ARG);
    CHECK(http_fake_add_header(&headers, "Key", "value\r") == ESP_ERR_INVALID_ARG);
    CHECK(http_fake_add_header(&headers, "Key", "value\n") == ESP_ERR_INVALID_ARG);
    for (size_t i = 0; i < 8; i++) {
        CHECK(http_fake_add_header(&headers, "Key", "value") == ESP_OK);
    }
    CHECK(http_fake_add_header(&headers, "Ninth", "value") == ESP_ERR_HTTPD_RESP_HDR);
}

int main(void)
{
    readonly_store();
    response_headers();
    REPORT();
}
