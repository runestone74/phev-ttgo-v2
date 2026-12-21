/* HTTPS OTA with rollback protection. */
#pragma once
#include <stdbool.h>
#include "esp_err.h"

/* Call early: reports whether this boot is a pending-verify image. */
bool ota_https_pending_verify(void);
/* Call once the app is healthy (e.g. MQTT connected) to cancel rollback. */
void ota_https_mark_valid(void);
/* Download and install from url, then reboot on success. */
esp_err_t ota_https_run(const char *url);
