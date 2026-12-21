#include "modem_lte.h"

#include "sdkconfig.h"

#if CONFIG_PHEV_BOARD_HAS_MODEM
#include <string.h>
#include "app_state.h"
#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_modem_api.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "phev_v2_protocol.h"

static const char *TAG = "lte";
static esp_modem_dce_t *s_dce;
static esp_netif_t *s_ppp;
static EventGroupHandle_t s_ev;
#define BIT_IP BIT0

static void on_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base; (void)data;
    if (id == IP_EVENT_PPP_GOT_IP) {
        ESP_LOGI(TAG, "PPP up");
        xEventGroupSetBits(s_ev, BIT_IP);
    } else if (id == IP_EVENT_PPP_LOST_IP) {
        ESP_LOGW(TAG, "PPP lost IP");
        xEventGroupClearBits(s_ev, BIT_IP);
    }
}

static void gpio_out(int pin, int level)
{
    if (pin < 0) return;
    gpio_reset_pin(pin);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, level);
}

static void power_on(void)
{
    gpio_out(CONFIG_PHEV_MODEM_POWER_EN_GPIO, 1);
    gpio_out(CONFIG_PHEV_MODEM_DTR_GPIO, 0); /* keep modem awake */
    gpio_out(CONFIG_PHEV_GNSS_ENABLE_GPIO, 1);
    /* PWRKEY pulse (SIMCom: >= 50 ms low->high->low on the LilyGO transistor) */
    gpio_out(CONFIG_PHEV_MODEM_PWRKEY_GPIO, 0);
    vTaskDelay(pdMS_TO_TICKS(100));
    gpio_set_level(CONFIG_PHEV_MODEM_PWRKEY_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(1000));
    gpio_set_level(CONFIG_PHEV_MODEM_PWRKEY_GPIO, 0);
}

esp_err_t modem_lte_start(const char *apn, int timeout_ms)
{
    s_ev = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, on_ip, NULL));
    power_on();

    esp_modem_dte_config_t dte = ESP_MODEM_DTE_DEFAULT_CONFIG();
    dte.uart_config.tx_io_num = CONFIG_PHEV_MODEM_TX_GPIO;
    dte.uart_config.rx_io_num = CONFIG_PHEV_MODEM_RX_GPIO;
    dte.uart_config.rts_io_num = UART_PIN_NO_CHANGE;
    dte.uart_config.cts_io_num = UART_PIN_NO_CHANGE;
    dte.uart_config.flow_control = ESP_MODEM_FLOW_CONTROL_NONE;
    dte.uart_config.baud_rate = CONFIG_PHEV_MODEM_BAUD;
    dte.uart_config.rx_buffer_size = 4096;
    dte.uart_config.tx_buffer_size = 1024;
    dte.task_stack_size = 4096;
    esp_modem_dce_config_t dce = ESP_MODEM_DCE_DEFAULT_CONFIG(apn);
    esp_netif_config_t ncfg = ESP_NETIF_DEFAULT_PPP();
    s_ppp = esp_netif_new(&ncfg);
    s_dce = esp_modem_new_dev(ESP_MODEM_DCE_SIM7600, &dte, &dce, s_ppp);
    if (!s_dce) return ESP_FAIL;

    esp_err_t err = ESP_FAIL;
    for (int i = 0; i < 20 && err != ESP_OK; i++) {
        err = esp_modem_sync(s_dce);
        if (err != ESP_OK) vTaskDelay(pdMS_TO_TICKS(1000));
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "modem not responding");
        return err;
    }
    int rssi = 99, ber = 99;
    esp_modem_get_signal_quality(s_dce, &rssi, &ber);
    ESP_LOGI(TAG, "modem ok, CSQ %d", rssi);
    err = esp_modem_set_mode(s_dce, ESP_MODEM_MODE_CMUX);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "CMUX failed, falling back to plain data mode");
        err = esp_modem_set_mode(s_dce, ESP_MODEM_MODE_DATA);
        if (err != ESP_OK) return err;
    }
    EventBits_t b = xEventGroupWaitBits(s_ev, BIT_IP, pdFALSE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
    if (!(b & BIT_IP)) return ESP_ERR_TIMEOUT;
    esp_netif_set_default_netif(s_ppp);
    return ESP_OK;
}

bool modem_lte_connected(void) { return s_ev && (xEventGroupGetBits(s_ev) & BIT_IP); }

esp_netif_t *modem_lte_netif(void) { return s_ppp; }

void modem_lte_update_status(void)
{
    if (!s_dce) return;
    char out[CONFIG_ESP_MODEM_C_API_STR_MAX];
    int rssi_dbm = 0;
    char rat[12] = "", op[32] = "";
    double lat = 0, lon = 0, acc = 0;
    bool fix = false;
    int rssi = 99, ber = 99;
    if (esp_modem_get_signal_quality(s_dce, &rssi, &ber) == ESP_OK && rssi >= 0 && rssi <= 31) rssi_dbm = -113 + 2 * rssi;
    if (esp_modem_at(s_dce, "AT+CPSI?", out, 1000) == ESP_OK) phev_v2_parse_cpsi(out, rat, sizeof rat);
    if (esp_modem_at(s_dce, "AT+COPS?", out, 1000) == ESP_OK) phev_v2_parse_cops(out, op, sizeof op);
#if CONFIG_PHEV_BOARD_T_SIM7670G_S3
    static bool gnss_on;
    if (!gnss_on) gnss_on = esp_modem_at(s_dce, "AT+CGNSSPWR=1", out, 2000) == ESP_OK;
    if (esp_modem_at(s_dce, "AT+CGNSSINFO", out, 1000) == ESP_OK) fix = phev_v2_parse_cgnssinfo(out, &lat, &lon, &acc);
#endif
    phev_v2_status_t *s = app_status_lock();
    s->modem_rssi_dbm = rssi_dbm;
    if (rat[0]) phev_v2_strlcpy(s->modem_rat, rat, sizeof s->modem_rat);
    if (op[0]) phev_v2_strlcpy(s->modem_operator, op, sizeof s->modem_operator);
    if (fix) {
        s->gps_lat = lat;
        s->gps_lon = lon;
        s->gps_accuracy_m = acc;
    }
    s->gps_fix = fix;
    app_status_unlock(false);
}

void modem_lte_power_off(void)
{
    if (!s_dce) return;
    char out[CONFIG_ESP_MODEM_C_API_STR_MAX];
    esp_modem_set_mode(s_dce, ESP_MODEM_MODE_COMMAND);
    esp_modem_at(s_dce, "AT+CPOF", out, 3000);
    gpio_out(CONFIG_PHEV_MODEM_POWER_EN_GPIO, 0);
}

#else /* WiFi-only build: no modem */

esp_err_t modem_lte_start(const char *apn, int timeout_ms)
{
    (void)apn; (void)timeout_ms;
    return ESP_ERR_NOT_SUPPORTED;
}
bool modem_lte_connected(void) { return false; }
esp_netif_t *modem_lte_netif(void) { return NULL; }
void modem_lte_update_status(void) {}
void modem_lte_power_off(void) {}

#endif
