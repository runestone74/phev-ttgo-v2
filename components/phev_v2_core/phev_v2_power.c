#include "phev_v2_power.h"

#include <string.h>

void phev_v2_power_cfg_default(phev_v2_power_cfg_t *cfg)
{
    if (!cfg) return;
    cfg->low_12v_sleep_mv = 11800;
    cfg->critical_12v_mv = 11400;
    cfg->hysteresis_mv = 300;
    cfg->idle_sleep_s = 600;
    cfg->wake_interval_s = 900;
    cfg->low_wake_s = 3600;
    cfg->critical_wake_s = 21600;
    cfg->min_valid_mv = 6000;
    cfg->max_valid_mv = 16500;
}

bool phev_v2_power_cfg_valid(const phev_v2_power_cfg_t *cfg)
{
    if (!cfg) return false;
    if (cfg->critical_12v_mv >= cfg->low_12v_sleep_mv) return false;
    if (cfg->critical_12v_mv < 10500 || cfg->low_12v_sleep_mv > 13000) return false;
    if (cfg->hysteresis_mv < 50 || cfg->hysteresis_mv > 1500) return false;
    if (cfg->min_valid_mv >= cfg->max_valid_mv) return false;
    if (cfg->wake_interval_s == 0 || cfg->low_wake_s == 0 || cfg->critical_wake_s == 0) return false;
    return true;
}

void phev_v2_power_init(phev_v2_power_t *p, const phev_v2_power_cfg_t *cfg)
{
    if (!p) return;
    memset(p, 0, sizeof(*p));
    if (cfg && phev_v2_power_cfg_valid(cfg)) p->cfg = *cfg;
    else phev_v2_power_cfg_default(&p->cfg);
    p->state = PHEV_PWR_NORMAL;
}

phev_v2_pwr_state_t phev_v2_power_update(phev_v2_power_t *p, uint32_t mv)
{
    if (!p) return PHEV_PWR_NORMAL;
    const phev_v2_power_cfg_t *c = &p->cfg;
    if (mv < c->min_valid_mv || mv > c->max_valid_mv) {
        p->fault_count++;
        return p->state; /* sensor fault: keep last decision */
    }
    p->fault_count = 0;
    p->last_mv = mv;
    switch (p->state) {
    case PHEV_PWR_NORMAL:
        if (mv <= c->critical_12v_mv) p->state = PHEV_PWR_CRITICAL;
        else if (mv <= c->low_12v_sleep_mv) p->state = PHEV_PWR_LOW;
        break;
    case PHEV_PWR_LOW:
        if (mv <= c->critical_12v_mv) p->state = PHEV_PWR_CRITICAL;
        else if (mv >= c->low_12v_sleep_mv + c->hysteresis_mv) p->state = PHEV_PWR_NORMAL;
        break;
    case PHEV_PWR_CRITICAL:
        if (mv >= c->low_12v_sleep_mv + c->hysteresis_mv) p->state = PHEV_PWR_NORMAL;
        else if (mv >= c->critical_12v_mv + c->hysteresis_mv) p->state = PHEV_PWR_LOW;
        break;
    }
    return p->state;
}

uint32_t phev_v2_power_adc_to_battery_mv(uint32_t adc_mv, uint32_t divider_x1000)
{
    return (uint32_t)(((uint64_t)adc_mv * divider_x1000 + 500) / 1000);
}

uint32_t phev_v2_power_sleep_seconds(const phev_v2_power_t *p, uint32_t idle_s, bool car_reachable,
                                     bool hvac_active)
{
    if (!p) return 0;
    switch (p->state) {
    case PHEV_PWR_CRITICAL: return p->cfg.critical_wake_s;
    case PHEV_PWR_LOW: return p->cfg.low_wake_s;
    default: break;
    }
    if (hvac_active) return 0;
    if (idle_s < p->cfg.idle_sleep_s) return 0;
    /* car out of range: back off to twice the normal interval */
    return car_reachable ? p->cfg.wake_interval_s : p->cfg.wake_interval_s * 2;
}

const char *phev_v2_power_state_str(phev_v2_pwr_state_t s)
{
    switch (s) {
    case PHEV_PWR_LOW: return "low";
    case PHEV_PWR_CRITICAL: return "critical";
    default: return "normal";
    }
}
