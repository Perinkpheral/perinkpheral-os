idf_component_register(SRCS "wifi_plan.c" "wifi_status.c" "wifi_credentials.c" "wifi_networks.c" "wifi_search.c" "signal_bars.c" "wifi.c" "net_time.c" "ota_stream.c" "ota_health.c"
                            "captive_dns.c" "captive_dns_task.c" "captive_portal.c" "neighbor.c"
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "../../../sdk"
                       REQUIRES deadlines board
                       PRIV_REQUIRES esp_wifi esp_netif esp_event esp_timer lwip)
# lwIP calls it and is linked before this library: kept by name.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u neighbor_ip4_input")
