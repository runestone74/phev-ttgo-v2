/* Captive setup portal: SoftAP "PHEV-REMOTE-SETUP" + DNS catch-all + config form saved to NVS. */
#pragma once
#include "esp_err.h"

/* Runs the portal forever; reboots after a valid config is saved. */
void prov_portal_run(void);
