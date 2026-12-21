#include "config_store.h"

#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "nvs.h"
#include "sdkconfig.h"

#define NS "phev_v2"
#define KEY "cfg"
#define MAGIC 0x50480003u

static const char *TAG = "cfg";

typedef struct {
    uint32_t magic;
    uint32_t size;
    phev_v2_config_t cfg;
} stored_t;

void config_store_kconfig_defaults(phev_v2_config_t *cfg)
{
    phev_v2_config_default(cfg);
#if defined(CONFIG_PHEV_BOARD_WIFI_ONLY)
    cfg->net_mode = PHEV_NET_WIFI_ONLY;
#elif defined(CONFIG_PHEV_BOARD_MESHTASTIC_UART)
    cfg->net_mode = PHEV_NET_MESHTASTIC;
    cfg->mesh_status_interval_s = CONFIG_PHEV_MESH_STATUS_INTERVAL_S;
    phev_v2_strlcpy(cfg->mesh_pin, CONFIG_PHEV_MESH_DEFAULT_PIN, sizeof cfg->mesh_pin);
#else
    cfg->net_mode = PHEV_NET_LTE;
#endif
    phev_v2_strlcpy(cfg->device_id, CONFIG_PHEV_DEFAULT_DEVICE_ID, sizeof cfg->device_id);
    phev_v2_strlcpy(cfg->topic_prefix, CONFIG_PHEV_DEFAULT_TOPIC_PREFIX, sizeof cfg->topic_prefix);
    phev_v2_strlcpy(cfg->mqtt_uri, CONFIG_PHEV_DEFAULT_MQTT_URI, sizeof cfg->mqtt_uri);
    phev_v2_strlcpy(cfg->apn, CONFIG_PHEV_DEFAULT_APN, sizeof cfg->apn);
    phev_v2_strlcpy(cfg->car_ssid, CONFIG_PHEV_DEFAULT_CAR_SSID, sizeof cfg->car_ssid);
    cfg->low_12v_sleep_mv = CONFIG_PHEV_LOW_12V_SLEEP_MV;
    cfg->critical_12v_mv = CONFIG_PHEV_CRITICAL_12V_MV;
    cfg->idle_sleep_s = CONFIG_PHEV_IDLE_SLEEP_S;
#ifdef CONFIG_PHEV_HA_DISCOVERY
    cfg->ha_discovery = true;
#else
    cfg->ha_discovery = false;
#endif
}

esp_err_t config_store_load(phev_v2_config_t *cfg)
{
    config_store_kconfig_defaults(cfg);
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READONLY, &h);
    if (err != ESP_OK) return ESP_ERR_NOT_FOUND;
    stored_t *st = calloc(1, sizeof(stored_t));
    if (!st) {
        nvs_close(h);
        return ESP_ERR_NO_MEM;
    }
    size_t len = sizeof(*st);
    err = nvs_get_blob(h, KEY, st, &len);
    nvs_close(h);
    if (err == ESP_OK && len == sizeof(*st) && st->magic == MAGIC && st->size == sizeof(phev_v2_config_t)) {
        memcpy(cfg, &st->cfg, sizeof(*cfg));
        free(st);
        ESP_LOGI(TAG, "loaded config for device '%s'", cfg->device_id);
        return ESP_OK;
    }
    free(st);
    ESP_LOGW(TAG, "no stored config (%s)", esp_err_to_name(err));
    return ESP_ERR_NOT_FOUND;
}

esp_err_t config_store_save(const phev_v2_config_t *cfg)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    stored_t *st = calloc(1, sizeof(stored_t));
    if (!st) {
        nvs_close(h);
        return ESP_ERR_NO_MEM;
    }
    st->magic = MAGIC;
    st->size = sizeof(phev_v2_config_t);
    memcpy(&st->cfg, cfg, sizeof(*cfg));
    err = nvs_set_blob(h, KEY, st, sizeof(*st));
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    free(st);
    return err;
}
