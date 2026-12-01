/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * Firmware over the network: main enters recovery for an upload and
 * refuses an upload itself; recovery writes the image (recovery/main/ota.c).
 */
#include "web_ota.h"

#include <stdbool.h>
#include <string.h>

#include "esp_http_server.h"

#include "host.h"
#include "ota.h"
#include "web_server.h"
#include "web_util.h"

static esp_err_t handle_ota_recovery(httpd_req_t *request)
{
    /* Entering recovery restarts the device. Writing an image there still needs a physical
     * OK. */
    char query[32], manual_value[6];
    bool manual = httpd_req_get_url_query_str(request, query, sizeof query) == ESP_OK &&
                  httpd_query_key_value(query, "manual", manual_value, sizeof manual_value) == ESP_OK &&
                  strcmp(manual_value, "true") == 0;
    const char *error = ota_enter_recovery(!manual);
    if (error) {
        return web_send_error(request, error);
    }
    esp_err_t result = web_send_ok(request, "Entering recovery.");
    host_stop_soon(HOST_STOP_RESTART);
    return result;
}

static esp_err_t handle_ota_release(httpd_req_t *request)
{
    return web_send_failure(request, "409 Conflict",
                            "Download perinkpheral.bin from the latest GitHub release, then click Device > "
                            "Enter recovery and install the file.");
}

esp_err_t web_server_refuse_firmware(httpd_req_t *request)
{
    httpd_resp_set_hdr(request, "Connection", "close");
    web_send_failure(request, "409 Conflict", "Enter recovery before uploading firmware.");
    return ESP_FAIL;
}

static esp_err_t handle_ota(httpd_req_t *request)
{
    return web_server_refuse_firmware(request);
}

const web_route_t WEB_OTA_ROUTES[] = {
    { "/api/ota/recovery", HTTP_POST, handle_ota_recovery, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_WAITS },
    { "/api/ota", HTTP_POST, handle_ota, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_WAITS },
    { "/api/ota/release", HTTP_POST, handle_ota_release, WEB_NO_MEMORY_NEED, WEB_OWN_PAGE, WEB_WAITS },
};
const size_t WEB_OTA_ROUTE_COUNT = WEB_ROUTE_COUNT(WEB_OTA_ROUTES);
