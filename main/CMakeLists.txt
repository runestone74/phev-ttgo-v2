idf_component_register(
    SRCS "main.c" "app_state.c" "config_store.c" "power_adc.c" "net_wifi.c" "modem_lte.c"
         "mqtt_bridge.c" "car_wifi.c" "prov_portal.c" "ota_https.c" "mesh_uart.c"
    INCLUDE_DIRS "."
    REQUIRES phev_v2_core phevcore nvs_flash esp_wifi esp_netif esp_event mqtt esp_http_server
             esp_http_client esp_https_ota app_update esp_adc driver esp_timer mbedtls lwip)
if(CONFIG_PHEV_MQTT_CUSTOM_CA)
    target_add_binary_data(${COMPONENT_LIB} "certs/mqtt_ca.pem" TEXT)
endif()
