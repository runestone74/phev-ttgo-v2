#include "net_wifi.h"

#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

static const char *TAG = "wifi";
static EventGroupHandle_t s_ev;
#define BIT_UP BIT0
#define BIT_FAIL BIT1
static esp_netif_t *s_sta, *s_ap, *s_pref;
static char s_ssid[33];
static volatile bool s_want;

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_ev, BIT_UP);
        xEventGroupSetBits(s_ev, BIT_FAIL);
        if (s_want) esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "STA '%s' got " IPSTR, s_ssid, IP2STR(&e->ip_info.ip));
        if (s_pref) esp_netif_set_default_netif(s_pref);
        xEventGroupClearBits(s_ev, BIT_FAIL);
        xEventGroupSetBits(s_ev, BIT_UP);
    }
}

esp_err_t net_wifi_init(bool with_ap)
{
    s_ev = xEventGroupCreate();
    s_sta = esp_netif_create_default_wifi_sta();
    if (with_ap) s_ap = esp_netif_create_default_wifi_ap();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(with_ap ? WIFI_MODE_APSTA : WIFI_MODE_STA));
    return esp_wifi_start();
}

esp_err_t net_wifi_connect(const char *ssid, const char *pass, int timeout_ms)
{
    if (!ssid || !ssid[0]) return ESP_ERR_INVALID_ARG;
    if (net_wifi_connected() && strcmp(s_ssid, ssid) == 0) return ESP_OK;
    s_want = false;
    esp_wifi_disconnect();
    wifi_config_t wc = {0};
    strncpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid));
    if (pass) strncpy((char *)wc.sta.password, pass, sizeof(wc.sta.password));
    wc.sta.threshold.authmode = (pass && pass[0]) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    strncpy(s_ssid, ssid, sizeof(s_ssid) - 1);
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    xEventGroupClearBits(s_ev, BIT_UP | BIT_FAIL);
    s_want = true;
    esp_wifi_connect();
    EventBits_t b = xEventGroupWaitBits(s_ev, BIT_UP, pdFALSE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
    return (b & BIT_UP) ? ESP_OK : ESP_ERR_TIMEOUT;
}

void net_wifi_disconnect(void)
{
    s_want = false;
    esp_wifi_disconnect();
    xEventGroupClearBits(s_ev, BIT_UP);
}

bool net_wifi_connected(void) { return s_ev && (xEventGroupGetBits(s_ev) & BIT_UP); }

const char *net_wifi_current_ssid(void) { return s_ssid; }

int net_wifi_rssi(void)
{
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) return ap.rssi;
    return 0;
}

void net_wifi_set_preferred_default(esp_netif_t *netif) { s_pref = netif; }

esp_netif_t *net_wifi_ap_netif(void) { return s_ap; }
