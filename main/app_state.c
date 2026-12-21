#include "app_state.h"

#include <string.h>
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

phev_v2_config_t g_cfg;

static SemaphoreHandle_t s_lock;
static phev_v2_status_t s_status;
static volatile bool s_changed;
static volatile int64_t s_last_activity_us;
static volatile app_request_t s_req;

void app_state_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    phev_v2_status_init(&s_status);
    s_last_activity_us = esp_timer_get_time();
}

phev_v2_status_t *app_status_lock(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    return &s_status;
}

void app_status_unlock(bool changed)
{
    if (changed) s_changed = true;
    xSemaphoreGive(s_lock);
}

void app_status_snapshot(phev_v2_status_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    memcpy(out, &s_status, sizeof(*out));
    xSemaphoreGive(s_lock);
}

bool app_status_take_changed(void)
{
    bool c = s_changed;
    s_changed = false;
    return c;
}

void app_mark_activity(void) { s_last_activity_us = esp_timer_get_time(); }

uint32_t app_idle_seconds(void) { return (uint32_t)((esp_timer_get_time() - s_last_activity_us) / 1000000); }

void app_request(app_request_t req) { s_req = req; }

app_request_t app_take_request(void)
{
    app_request_t r = s_req;
    s_req = APP_REQ_NONE;
    return r;
}
