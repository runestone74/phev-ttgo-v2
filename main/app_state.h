/* Shared runtime state: config, live status snapshot and activity tracking. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "phev_v2_config.h"
#include "phev_v2_protocol.h"

extern phev_v2_config_t g_cfg;

void app_state_init(void);
/* Thread-safe status access: lock, mutate/copy, unlock. */
phev_v2_status_t *app_status_lock(void);
void app_status_unlock(bool changed);
void app_status_snapshot(phev_v2_status_t *out);
bool app_status_take_changed(void);
/* Record activity (car update or command) to postpone idle deep sleep. */
void app_mark_activity(void);
uint32_t app_idle_seconds(void);
/* Deferred actions requested from MQTT/control handlers. */
typedef enum { APP_REQ_NONE = 0, APP_REQ_REBOOT, APP_REQ_OTA, APP_REQ_SLEEP } app_request_t;
void app_request(app_request_t req);
app_request_t app_take_request(void);
