/* WiFi station helper shared by car WiFi and WiFi-only uplink. */
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "esp_netif.h"

esp_err_t net_wifi_init(bool with_ap);
/* Connect STA (blocking up to timeout_ms). */
esp_err_t net_wifi_connect(const char *ssid, const char *pass, int timeout_ms);
void net_wifi_disconnect(void);
bool net_wifi_connected(void);
const char *net_wifi_current_ssid(void);
int net_wifi_rssi(void);
/* When set (LTE mode), this netif is re-asserted as default route whenever the STA gets an IP. */
void net_wifi_set_preferred_default(esp_netif_t *netif);
esp_netif_t *net_wifi_ap_netif(void);
