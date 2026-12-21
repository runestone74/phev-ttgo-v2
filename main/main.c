/*
 * phev-ttgo v2 - Mitsubishi Outlander PHEV remote bridge for 4G LTE Cat-1 ESP32 boards.
 * Startup: NVS -> config/provisioning -> 12 V guard -> network (LTE PPP or WiFi) -> TLS MQTT -> car WiFi/phevcore.
 */
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "app_state.h"
#include "car_wifi.h"
#include "config_store.h"
#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mesh_uart.h"
#include "modem_lte.h"
#include "mqtt_bridge.h"
#include "net_wifi.h"
#include "nvs_flash.h"
#include "ota_https.h"
#include "phev_v2_power.h"
#include "power_adc.h"
#include "prov_portal.h"
#include "sdkconfig.h"

static const char *TAG = "main";
static phev_v2_power_t s_power;

static void enter_deep_sleep(uint32_t seconds, const char *why)
{
    ESP_LOGW(TAG, "deep sleep %lu s (%s)", (unsigned long)seconds, why);
    mqtt_bridge_go_offline();
    modem_lte_power_off();
    esp_wifi_stop();
    esp_sleep_enable_timer_wakeup((uint64_t)seconds * 1000000ULL);
    esp_deep_sleep_start();
}

static bool setup_button_held(void)
{
#if CONFIG_PHEV_SETUP_BUTTON_GPIO >= 0
    gpio_reset_pin(CONFIG_PHEV_SETUP_BUTTON_GPIO);
    gpio_set_direction(CONFIG_PHEV_SETUP_BUTTON_GPIO, GPIO_MODE_INPUT);
    gpio_set_pull_mode(CONFIG_PHEV_SETUP_BUTTON_GPIO, GPIO_PULLUP_ONLY);
    for (int i = 0; i < 50; i++) {
        if (gpio_get_level(CONFIG_PHEV_SETUP_BUTTON_GPIO) != 0) return false;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return true;
#else
    return false;
#endif
}

static void update_12v(void)
{
    int mv = power_adc_read_battery_mv();
    if (mv < 0) return;
    phev_v2_power_update(&s_power, (uint32_t)mv);
    phev_v2_status_t *s = app_status_lock();
    bool changed = s->battery12v_mv < 0 || abs(s->battery12v_mv - mv) > 100;
    s->battery12v_mv = mv;
    app_status_unlock(changed);
}

static void update_time(void)
{
    time_t now = time(NULL);
    if (now < 1700000000) return; /* not synced yet */
    struct tm tm;
    gmtime_r(&now, &tm);
    phev_v2_status_t *s = app_status_lock();
    strftime(s->date_sync, sizeof s->date_sync, "%Y-%m-%dT%H:%M:%SZ", &tm);
    app_status_unlock(false);
}

static void on_mqtt_connected(void) { ota_https_mark_valid(); }

static void on_commands(const phev_v2_cmd_list_t *cmds) { car_wifi_submit(cmds); }

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    app_state_init();
    ESP_LOGI(TAG, "phev-ttgo v2 %s, OTA pending verify: %d", CONFIG_PHEV_FW_VERSION, ota_https_pending_verify());

    bool provisioned = config_store_load(&g_cfg) == ESP_OK;
#if defined(CONFIG_PHEV_BOARD_MESHTASTIC_UART)
    g_cfg.net_mode = PHEV_NET_MESHTASTIC;
#elif !defined(CONFIG_PHEV_BOARD_HAS_MODEM)
    g_cfg.net_mode = PHEV_NET_WIFI_ONLY;
#endif
    uint32_t cfg_err = phev_v2_config_validate(&g_cfg);
    ESP_ERROR_CHECK(net_wifi_init(false));
    if (!provisioned || cfg_err || setup_button_held()) {
        if (cfg_err) ESP_LOGW(TAG, "config invalid: %s", phev_v2_config_error_str(cfg_err));
        prov_portal_run(); /* never returns */
    }

    /* 12 V guard before turning on any radio-heavy work */
    phev_v2_power_cfg_t pc;
    phev_v2_power_cfg_default(&pc);
    pc.low_12v_sleep_mv = g_cfg.low_12v_sleep_mv;
    pc.critical_12v_mv = g_cfg.critical_12v_mv;
    pc.idle_sleep_s = g_cfg.idle_sleep_s;
    phev_v2_power_init(&s_power, &pc);
    if (power_adc_init() == ESP_OK) {
        update_12v();
        if (s_power.state == PHEV_PWR_CRITICAL) enter_deep_sleep(s_power.cfg.critical_wake_s, "12V critical at boot");
    }

#if CONFIG_PHEV_BOARD_MESHTASTIC_UART
    /* Meshtastic: no IP uplink, no LTE, no home WiFi. Stay on the car AP continuously. */
    {
        phev_v2_status_t *s = app_status_lock();
        phev_v2_strlcpy(s->modem_rat, "MESH", sizeof s->modem_rat);
        app_status_unlock(false);
    }
    ESP_ERROR_CHECK(car_wifi_start());
    ESP_ERROR_CHECK(mesh_uart_start());
    for (uint32_t mt = 1;; mt++) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        switch (app_take_request()) {
        case APP_REQ_REBOOT: esp_restart(); break;
        case APP_REQ_SLEEP: enter_deep_sleep(s_power.cfg.wake_interval_s, "sleep requested"); break;
        default: break;
        }
        if (mt % 10 == 0) update_12v();
        if (s_power.state != PHEV_PWR_NORMAL) {
            phev_v2_status_t snap;
            app_status_snapshot(&snap);
            uint32_t sl = phev_v2_power_sleep_seconds(&s_power, 0, car_wifi_reachable(), snap.hvac_operating);
            if (sl) {
                mesh_uart_send_status();
                enter_deep_sleep(sl, phev_v2_power_state_str(s_power.state));
            }
        }
    }
#endif

    /* uplink */
    if (g_cfg.net_mode == PHEV_NET_LTE) {
        err = modem_lte_start(g_cfg.apn, 120000);
        if (err != ESP_OK) enter_deep_sleep(s_power.cfg.wake_interval_s, "LTE attach failed");
        net_wifi_set_preferred_default(modem_lte_netif());
    } else {
        err = net_wifi_connect(g_cfg.home_ssid, g_cfg.home_pass, 30000);
        if (err != ESP_OK) enter_deep_sleep(s_power.cfg.wake_interval_s, "home WiFi failed");
        phev_v2_status_t *s = app_status_lock();
        phev_v2_strlcpy(s->modem_rat, "WIFI", sizeof s->modem_rat);
        app_status_unlock(false);
    }

    esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    esp_netif_sntp_init(&sntp);

    ESP_ERROR_CHECK(mqtt_bridge_start(on_commands, on_mqtt_connected));
    ESP_ERROR_CHECK(car_wifi_start());

    uint32_t tick = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        tick++;
        switch (app_take_request()) {
        case APP_REQ_REBOOT:
            ESP_LOGI(TAG, "reboot requested");
            mqtt_bridge_go_offline();
            esp_restart();
            break;
        case APP_REQ_OTA:
            ota_https_run(g_cfg.ota_url);
            break;
        case APP_REQ_SLEEP:
            enter_deep_sleep(s_power.cfg.wake_interval_s, "sleep requested");
            break;
        default:
            break;
        }
        if (tick % 10 == 0) update_12v();
        if (tick % 60 == 5 && g_cfg.net_mode == PHEV_NET_LTE) modem_lte_update_status();
        if (g_cfg.net_mode == PHEV_NET_WIFI_ONLY && tick % 30 == 0) {
            phev_v2_status_t *s = app_status_lock();
            s->modem_rssi_dbm = net_wifi_rssi();
            app_status_unlock(false);
        }
        update_time();
        if (app_status_take_changed() || tick % CONFIG_PHEV_STATUS_INTERVAL_S == 0) mqtt_bridge_publish_status();

        phev_v2_status_t snap;
        app_status_snapshot(&snap);
        uint32_t sleep_s = phev_v2_power_sleep_seconds(&s_power, app_idle_seconds(), car_wifi_reachable(), snap.hvac_operating);
        if (sleep_s) {
            mqtt_bridge_publish_status();
            enter_deep_sleep(sleep_s, phev_v2_power_state_str(s_power.state));
        }
    }
}
