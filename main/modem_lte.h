/* SIM7670G / A7670E LTE Cat-1 uplink via esp_modem (CMUX: PPP data + AT side channel). */
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "esp_netif.h"

esp_err_t modem_lte_start(const char *apn, int timeout_ms);
bool modem_lte_connected(void);
esp_netif_t *modem_lte_netif(void);
/* Refresh rssi/rat/operator (+GNSS if enabled) into the shared status. */
void modem_lte_update_status(void);
/* Power the modem down before deep sleep. */
void modem_lte_power_off(void);
