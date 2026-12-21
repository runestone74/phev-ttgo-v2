#include "mqtt_bridge.h"

#include <string.h>
#include "app_state.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mqtt_client.h"
#include "sdkconfig.h"

static const char *TAG = "mqtt";
static esp_mqtt_client_handle_t s_client;
static volatile bool s_connected;
static mqtt_bridge_cmd_cb_t s_on_cmds;
static mqtt_bridge_connected_cb_t s_on_connected;
static char t_avail[128], t_version[128], t_status[128], t_cmds[128], t_ctrl[128];
static char s_rx[2048];
static size_t s_rx_len;
static char s_rx_topic[128];

#if CONFIG_PHEV_MQTT_CUSTOM_CA
extern const char mqtt_ca_pem_start[] asm("_binary_mqtt_ca_pem_start");
#endif

static void publish_discovery(void)
{
    static char topic[160], payload[1024];
    for (int k = 0; k < PHEV_DISC_COUNT; k++) {
        if (phev_v2_discovery_topic(topic, sizeof topic, "homeassistant", g_cfg.device_id, (phev_v2_disc_kind_t)k) < 0) continue;
        int n = phev_v2_discovery_payload(payload, sizeof payload, g_cfg.topic_prefix, g_cfg.device_id,
                                          CONFIG_PHEV_FW_VERSION, (phev_v2_disc_kind_t)k);
        if (n > 0) esp_mqtt_client_publish(s_client, topic, payload, n, 1, 1);
    }
}

static bool topic_is(const char *t, int len, const char *want)
{
    return (size_t)len == strlen(want) && memcmp(t, want, (size_t)len) == 0;
}

static void handle_message(const char *topic, const char *data, size_t len)
{
    if (strcmp(topic, t_ctrl) == 0) {
        switch (phev_v2_parse_control(data, len)) {
        case PHEV_CTRL_REBOOT: app_request(APP_REQ_REBOOT); break;
        case PHEV_CTRL_FORCE_OTA: app_request(APP_REQ_OTA); break;
        case PHEV_CTRL_SLEEP: app_request(APP_REQ_SLEEP); break;
        default: ESP_LOGW(TAG, "unknown control payload"); break;
        }
        return;
    }
    if (strcmp(topic, t_cmds) == 0) {
        static phev_v2_cmd_list_t list;
        int r = phev_v2_parse_commands(data, len, &list);
        if (r != PHEV_PARSE_OK) {
            ESP_LOGW(TAG, "bad command payload (%d)", r);
            return;
        }
        app_mark_activity();
        if (s_on_cmds) s_on_cmds(&list);
    }
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base;
    esp_mqtt_event_handle_t ev = (esp_mqtt_event_handle_t)data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "connected");
        s_connected = true;
        esp_mqtt_client_publish(s_client, t_avail, "online", 0, 1, 1);
        esp_mqtt_client_publish(s_client, t_version, CONFIG_PHEV_FW_VERSION, 0, 1, 1);
        esp_mqtt_client_subscribe(s_client, t_cmds, 1);
        esp_mqtt_client_subscribe(s_client, t_ctrl, 1);
        if (g_cfg.ha_discovery) publish_discovery();
        if (s_on_connected) s_on_connected();
        mqtt_bridge_publish_status();
        break;
    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "disconnected");
        s_connected = false;
        break;
    case MQTT_EVENT_DATA:
        if (ev->current_data_offset == 0) {
            s_rx_len = 0;
            s_rx_topic[0] = '\0';
            if (ev->topic_len > 0 && (size_t)ev->topic_len < sizeof s_rx_topic) {
                memcpy(s_rx_topic, ev->topic, (size_t)ev->topic_len);
                s_rx_topic[ev->topic_len] = '\0';
            }
        }
        if (s_rx_len + (size_t)ev->data_len >= sizeof s_rx) {
            ESP_LOGW(TAG, "payload too large, dropped");
            s_rx_topic[0] = '\0';
            break;
        }
        memcpy(s_rx + s_rx_len, ev->data, (size_t)ev->data_len);
        s_rx_len += (size_t)ev->data_len;
        if (s_rx_len >= (size_t)ev->total_data_len && s_rx_topic[0]) {
            s_rx[s_rx_len] = '\0';
            handle_message(s_rx_topic, s_rx, s_rx_len);
        }
        (void)topic_is;
        break;
    case MQTT_EVENT_ERROR:
        ESP_LOGW(TAG, "error");
        break;
    default:
        break;
    }
}

esp_err_t mqtt_bridge_start(mqtt_bridge_cmd_cb_t on_cmds, mqtt_bridge_connected_cb_t on_connected)
{
    s_on_cmds = on_cmds;
    s_on_connected = on_connected;
    const char *p = g_cfg.topic_prefix, *id = g_cfg.device_id;
    if (phev_v2_topic(t_avail, sizeof t_avail, p, id, "availability") < 0 ||
        phev_v2_topic(t_version, sizeof t_version, p, id, "version") < 0 ||
        phev_v2_topic(t_status, sizeof t_status, p, id, "status") < 0 ||
        phev_v2_topic(t_cmds, sizeof t_cmds, p, id, "commands") < 0 ||
        phev_v2_topic(t_ctrl, sizeof t_ctrl, p, id, "control") < 0)
        return ESP_ERR_INVALID_SIZE;

    static char client_id[48];
    snprintf(client_id, sizeof client_id, "phev-ttgo-%s", id);
    esp_mqtt_client_config_t cfg = {
        .broker.address.uri = g_cfg.mqtt_uri,
        .credentials.client_id = client_id,
        .credentials.username = g_cfg.mqtt_user[0] ? g_cfg.mqtt_user : NULL,
        .credentials.authentication.password = g_cfg.mqtt_pass[0] ? g_cfg.mqtt_pass : NULL,
        .session.last_will.topic = t_avail,
        .session.last_will.msg = "offline",
        .session.last_will.qos = 1,
        .session.last_will.retain = 1,
        .session.keepalive = 60,
        .network.reconnect_timeout_ms = 10000,
        .buffer.size = 2048,
    };
    if (strncmp(g_cfg.mqtt_uri, "mqtts://", 8) == 0 || strncmp(g_cfg.mqtt_uri, "wss://", 6) == 0) {
#if CONFIG_PHEV_MQTT_CUSTOM_CA
        cfg.broker.verification.certificate = mqtt_ca_pem_start;
#else
        cfg.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
#endif
    }
    s_client = esp_mqtt_client_init(&cfg);
    if (!s_client) return ESP_FAIL;
    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, on_event, NULL);
    return esp_mqtt_client_start(s_client);
}

bool mqtt_bridge_connected(void) { return s_connected; }

esp_err_t mqtt_bridge_publish_status(void)
{
    if (!s_client || !s_connected) return ESP_ERR_INVALID_STATE;
    static phev_v2_status_t snap;
    static char buf[1536];
    app_status_snapshot(&snap);
    int n = phev_v2_status_encode(&snap, buf, sizeof buf);
    if (n < 0) return ESP_ERR_INVALID_SIZE;
    return esp_mqtt_client_publish(s_client, t_status, buf, n, 1, 1) >= 0 ? ESP_OK : ESP_FAIL;
}

void mqtt_bridge_go_offline(void)
{
    if (!s_client) return;
    if (s_connected) {
        esp_mqtt_client_publish(s_client, t_avail, "offline", 0, 1, 1);
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    esp_mqtt_client_stop(s_client);
    s_connected = false;
}
