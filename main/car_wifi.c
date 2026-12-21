#include "car_wifi.h"

#include <stdlib.h>
#include <string.h>
#include "app_state.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "net_wifi.h"
#include "sdkconfig.h"

#if CONFIG_PHEV_WITH_PHEVCORE
#include "phev/phev.h"
#endif

static const char *TAG = "car";
static QueueHandle_t s_q;
static volatile bool s_reachable;

#define CAR_HOST "192.168.8.46"
#define CAR_PORT 8080
#define WIFI_ONLY_CAR_WINDOW_MS (90 * 1000)
#define WIFI_ONLY_HOME_WINDOW_MS (5 * 60 * 1000)

#if CONFIG_PHEV_WITH_PHEVCORE
static phevCtx_t *s_phev;

static void refresh_status(phevCtx_t *ctx)
{
    phev_v2_status_t *s = app_status_lock();
    int pct = phev_batteryLevel(ctx);
    if (pct >= 0 && pct <= 100) s->battery_percent = pct;
    s->charging = phev_chargingStatus(ctx) > 0;
    int rem = phev_remainingChargeTime(ctx);
    s->charge_time_remaining = rem > 0 ? rem : 0;
    phevServiceHVAC_t *h = phev_HVACStatus(ctx);
    if (h) {
        s->hvac_operating = h->operating;
        switch (h->mode) {
        case 1: s->hvac_mode = PHEV_HVAC_COOL; break;
        case 2: s->hvac_mode = PHEV_HVAC_HEAT; break;
        case 3: s->hvac_mode = PHEV_HVAC_DEFROST; break;
        default: s->hvac_mode = PHEV_HVAC_OFF; break;
        }
        free(h);
    }
    int locked = phev_isLocked(ctx);
    if (locked >= 0) s->locked = locked > 0;
    app_status_unlock(true);
}

static int phev_event(phevEvent_t *ev)
{
    switch (ev->type) {
    case PHEV_CONNECTED:
        ESP_LOGI(TAG, "car connected");
        s_reachable = true;
        break;
    case PHEV_DISCONNECTED:
        s_reachable = false;
        break;
    case PHEV_REGISTER_UPDATE:
        app_mark_activity();
        if (ev->reg == KO_WF_BATT_LEVEL_INFO_REP_EVR && ev->length > 0) {
            int pct = phev_v2_reg29_to_percent(ev->data[0]);
            if (pct >= 0) {
                phev_v2_status_t *s = app_status_lock();
                s->battery_percent = pct;
                app_status_unlock(true);
            }
        }
        refresh_status(ev->ctx);
        break;
    default:
        break;
    }
    return 0;
}

static void phev_task(void *arg)
{
    (void)arg;
    phev_start(s_phev); /* blocking service loop */
    vTaskDelete(NULL);
}

static phevAirConTime_t to_time(int t)
{
    if (t == 2 || t == 20) return T20MIN;
    if (t == 3 || t == 30) return T30MIN;
    return T10MIN;
}

static void execute(const phev_v2_cmd_t *c)
{
    if (!s_phev) return;
    switch (c->type) {
    case PHEV_CMD_AIRCON_ON: phev_airCon(s_phev, true, NULL); break;
    case PHEV_CMD_AIRCON_OFF: phev_airCon(s_phev, false, NULL); break;
    case PHEV_CMD_HVAC_MODE: {
        phevAirConMode_t m = c->hvac_mode == PHEV_HVAC_HEAT ? HEAT : c->hvac_mode == PHEV_HVAC_DEFROST ? WINDSCREEN : COOL;
        phev_airConMode(s_phev, m, to_time(c->hvac_time), NULL);
        break;
    }
    case PHEV_CMD_HEADLIGHTS_ON: phev_headLights(s_phev, true, NULL); break;
    case PHEV_CMD_HEADLIGHTS_OFF: phev_headLights(s_phev, false, NULL); break;
    case PHEV_CMD_PARKING_ON: phev_parkingLights(s_phev, true, NULL); break;
    case PHEV_CMD_PARKING_OFF: phev_parkingLights(s_phev, false, NULL); break;
    case PHEV_CMD_UPDATE_REGISTER: phev_service_setRegister(s_phev->serviceCtx, c->reg, c->values, c->value_count); break;
    default: break;
    }
}
#else
static void execute(const phev_v2_cmd_t *c) { ESP_LOGW(TAG, "phevcore disabled, dropping command %d", c->type); }
#endif

static void drain_queue(void)
{
    phev_v2_cmd_t c;
    while (xQueueReceive(s_q, &c, 0) == pdTRUE) {
        ESP_LOGI(TAG, "executing command %d", c.type);
        execute(&c);
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

static void car_task(void *arg)
{
    (void)arg;
    bool alternate = g_cfg.net_mode == PHEV_NET_WIFI_ONLY;
    for (;;) {
        if (net_wifi_connect(g_cfg.car_ssid, g_cfg.car_pass, 20000) == ESP_OK) {
#if CONFIG_PHEV_WITH_PHEVCORE
            if (!s_phev) {
                static uint8_t mac[6];
                esp_read_mac(mac, ESP_MAC_WIFI_STA);
                phevSettings_t st = {
                    .host = CAR_HOST,
                    .port = CAR_PORT,
                    .registerDevice = false,
                    .mac = mac,
                    .handler = phev_event,
                    .my18 = true,
                };
                s_phev = phev_init(st);
                xTaskCreate(phev_task, "phev", 8192, NULL, 5, NULL);
            }
#endif
            int64_t until = alternate ? WIFI_ONLY_CAR_WINDOW_MS : INT32_MAX;
            for (int64_t t = 0; t < until && net_wifi_connected(); t += 1000) {
                drain_queue();
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
        } else {
            s_reachable = false;
            ESP_LOGW(TAG, "car AP '%s' not reachable", g_cfg.car_ssid);
        }
        if (alternate) {
            /* back to home WiFi for the uplink window */
            if (net_wifi_connect(g_cfg.home_ssid, g_cfg.home_pass, 20000) != ESP_OK) ESP_LOGW(TAG, "home WiFi failed");
            vTaskDelay(pdMS_TO_TICKS(WIFI_ONLY_HOME_WINDOW_MS));
        } else {
            vTaskDelay(pdMS_TO_TICKS(10000));
        }
    }
}

esp_err_t car_wifi_start(void)
{
    s_q = xQueueCreate(16, sizeof(phev_v2_cmd_t));
    if (!s_q) return ESP_ERR_NO_MEM;
    return xTaskCreate(car_task, "car_wifi", 6144, NULL, 4, NULL) == pdPASS ? ESP_OK : ESP_FAIL;
}

bool car_wifi_reachable(void) { return s_reachable; }

void car_wifi_submit(const phev_v2_cmd_list_t *cmds)
{
    for (size_t i = 0; i < cmds->count; i++) {
        if (xQueueSend(s_q, &cmds->cmds[i], 0) != pdTRUE) ESP_LOGW(TAG, "command queue full");
    }
}
