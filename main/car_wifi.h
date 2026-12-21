/* Car WiFi (Outlander PHEV "REMOTE..." AP) + phevcore adapter. */
#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "phev_v2_protocol.h"

/* LTE mode: keep STA on car AP permanently.
 * WiFi-only mode: alternate between home WiFi (uplink) and short car windows. */
esp_err_t car_wifi_start(void);
bool car_wifi_reachable(void);
/* Queue commands for the car (executed immediately or in the next car window). */
void car_wifi_submit(const phev_v2_cmd_list_t *cmds);
