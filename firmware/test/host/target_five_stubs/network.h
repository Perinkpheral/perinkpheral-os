// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
typedef struct {
    bool valid;
} esp_netif_t;
typedef struct {
    uint8_t bytes[4];
} test_ip_t;
typedef struct {
    test_ip_t ip;
} esp_netif_ip_info_t;
#define IPSTR      "%u.%u.%u.%u"
#define IP2STR(ip) (ip)->bytes[0], (ip)->bytes[1], (ip)->bytes[2], (ip)->bytes[3]
typedef const char *esp_event_base_t;
extern const char   test_wifi_event[], test_ip_event[];
#define WIFI_EVENT test_wifi_event
#define IP_EVENT   test_ip_event
enum {
    ESP_EVENT_ANY_ID = -1,
    WIFI_EVENT_STA_CONNECTED = 1,
    WIFI_EVENT_STA_DISCONNECTED,
    IP_EVENT_STA_GOT_IP,
    WPA3_SAE_PWE_BOTH,
    WIFI_ALL_CHANNEL_SCAN,
    WIFI_CONNECT_AP_BY_SIGNAL,
    WIFI_SCAN_TYPE_ACTIVE,
    WIFI_AUTH_OPEN,
    WIFI_FAST_SCAN,
    WIFI_IF_STA,
    WIFI_IF_AP,
    WIFI_STORAGE_RAM,
    WIFI_MODE_APSTA,
    WIFI_MODE_AP
};
typedef struct {
    uint8_t reason, bssid[6];
} wifi_event_sta_disconnected_t;
typedef struct {
    struct {
        uint8_t ssid[32], password[64], bssid[6], channel;
        int     sae_pwe_h2e, scan_method, sort_method;
        bool    bssid_set;
    } sta;
    struct {
        uint8_t ssid[32];
        int     ssid_len, channel, max_connection, authmode;
    } ap;
} wifi_config_t;
typedef struct {
    bool nvs_enable;
} wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() ((wifi_init_config_t){ .nvs_enable = true })
typedef struct {
    uint8_t *ssid;
    int      scan_type;
    struct {
        struct {
            int min, max;
        } active;
    } scan_time;
} wifi_scan_config_t;
typedef struct {
    uint8_t bssid[6], primary;
    int8_t  rssi;
    int     authmode;
} wifi_ap_record_t;
esp_err_t    esp_netif_init(void);
esp_netif_t *esp_netif_create_default_wifi_ap(void);
esp_netif_t *esp_netif_create_default_wifi_sta(void);
esp_err_t    esp_netif_set_hostname(esp_netif_t *, const char *);
esp_err_t    esp_netif_get_ip_info(esp_netif_t *, esp_netif_ip_info_t *);
esp_err_t    esp_event_loop_create_default(void);
esp_err_t    esp_event_handler_register(esp_event_base_t, int32_t,
                                        void (*)(void *, esp_event_base_t, int32_t, void *), void *);
esp_err_t    esp_wifi_init(const wifi_init_config_t *);
esp_err_t    esp_wifi_set_storage(int);
esp_err_t    esp_wifi_set_mode(int);
esp_err_t    esp_wifi_set_config(int, const wifi_config_t *);
esp_err_t    esp_wifi_start(void);
esp_err_t    esp_wifi_connect(void);
esp_err_t    esp_wifi_set_max_tx_power(int8_t);
esp_err_t    esp_wifi_get_max_tx_power(int8_t *);
esp_err_t    esp_wifi_scan_start(const wifi_scan_config_t *, bool);
esp_err_t    esp_wifi_scan_get_ap_num(uint16_t *);
esp_err_t    esp_wifi_scan_get_ap_record(wifi_ap_record_t *);
esp_err_t    esp_wifi_clear_ap_list(void);
esp_err_t    mdns_init(void);
esp_err_t    mdns_hostname_set(const char *);
esp_err_t    mdns_service_add(const char *, const char *, const char *, uint16_t, const void *, size_t);
