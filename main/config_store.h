/* NVS-backed persistence of phev_v2_config_t. */
#pragma once
#include "esp_err.h"
#include "phev_v2_config.h"

/* Fill cfg from Kconfig defaults, then overlay NVS. Returns ESP_ERR_NOT_FOUND if never provisioned. */
esp_err_t config_store_load(phev_v2_config_t *cfg);
esp_err_t config_store_save(const phev_v2_config_t *cfg);
void config_store_kconfig_defaults(phev_v2_config_t *cfg);
