/* TLS MQTT bridge: availability/LWT, version, status, HA discovery, command dispatch. */
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "phev_v2_protocol.h"

typedef void (*mqtt_bridge_cmd_cb_t)(const phev_v2_cmd_list_t *cmds);
typedef void (*mqtt_bridge_connected_cb_t)(void);

esp_err_t mqtt_bridge_start(mqtt_bridge_cmd_cb_t on_cmds, mqtt_bridge_connected_cb_t on_connected);
bool mqtt_bridge_connected(void);
esp_err_t mqtt_bridge_publish_status(void);
/* Publish retained "offline" and stop (before reboot / deep sleep). */
void mqtt_bridge_go_offline(void);
