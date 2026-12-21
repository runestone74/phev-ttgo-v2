#include <stdbool.h>
#include "ota_https.h"

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"

static const char *TAG = "ota";

bool ota_https_pending_verify(void)
{
    esp_ota_img_states_t st;
    const esp_partition_t *running = esp_ota_get_running_partition();
    return running && esp_ota_get_state_partition(running, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
}

void ota_https_mark_valid(void)
{
    if (ota_https_pending_verify()) {
        ESP_LOGI(TAG, "new image verified, cancelling rollback");
        esp_ota_mark_app_valid_cancel_rollback();
    }
}

esp_err_t ota_https_run(const char *url)
{
    if (!url || !url[0]) {
        ESP_LOGW(TAG, "no OTA URL configured");
        return ESP_ERR_INVALID_ARG;
    }
    esp_http_client_config_t http = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 30000,
        .keep_alive_enable = true,
    };
    esp_https_ota_config_t cfg = {.http_config = &http};
    ESP_LOGI(TAG, "OTA from %s", url);
    esp_err_t err = esp_https_ota(&cfg);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "OTA ok, rebooting");
        esp_restart();
    }
    ESP_LOGE(TAG, "OTA failed: %s", esp_err_to_name(err));
    return err;
}
