idf_component_register(SRCS "yaykit_wifi.c" "yk_wifi_creds.c" "yk_wifi_ap.c" "yk_wifi_timing.c" "yk_wifi_list.c"
    INCLUDE_DIRS "include"
    REQUIRES json wifi_provisioning esp_wifi
    PRIV_REQUIRES esp_netif esp_event esp_timer console nvs_flash)
# 开发版 only (Kconfig YK_WIFI_DEV_FAULTS, yk_wifi_dev.h): Wi-Fi going wrong on purpose. The link wraps esp_wifi_connect();
# off, nothing of it is built or linked.
if(CONFIG_YK_WIFI_DEV_FAULTS)
    target_sources(${COMPONENT_LIB} PRIVATE "yk_wifi_dev.c")
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_wifi_connect")
endif()
