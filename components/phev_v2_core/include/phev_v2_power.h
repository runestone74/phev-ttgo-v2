/*
 * phev_v2_power - 12 V starter battery guard and deep-sleep policy (pure C).
 * The module must never drain the car's 12 V battery.
 */
#ifndef PHEV_V2_POWER_H
#define PHEV_V2_POWER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PHEV_PWR_NORMAL = 0,
    PHEV_PWR_LOW,       /* below low_12v_sleep_mv: sleep, wake rarely */
    PHEV_PWR_CRITICAL,  /* below critical_12v_mv: radios off, very long sleep */
} phev_v2_pwr_state_t;

typedef struct {
    uint32_t low_12v_sleep_mv;   /* default 11800 */
    uint32_t critical_12v_mv;    /* default 11400 */
    uint32_t hysteresis_mv;      /* default 300 */
    uint32_t idle_sleep_s;       /* default 600: idle/unreachable time before deep sleep */
    uint32_t wake_interval_s;    /* default 900: normal idle wake interval */
    uint32_t low_wake_s;         /* default 3600 */
    uint32_t critical_wake_s;    /* default 21600 */
    uint32_t min_valid_mv;       /* readings outside [min,max] are sensor faults */
    uint32_t max_valid_mv;
} phev_v2_power_cfg_t;

typedef struct {
    phev_v2_power_cfg_t cfg;
    phev_v2_pwr_state_t state;
    uint32_t last_mv;
    uint32_t fault_count;
} phev_v2_power_t;

void phev_v2_power_cfg_default(phev_v2_power_cfg_t *cfg);
bool phev_v2_power_cfg_valid(const phev_v2_power_cfg_t *cfg);
void phev_v2_power_init(phev_v2_power_t *p, const phev_v2_power_cfg_t *cfg);

/* Feed a 12 V reading in mV; returns the new state. */
phev_v2_pwr_state_t phev_v2_power_update(phev_v2_power_t *p, uint32_t mv);

/* Convert ADC pin millivolts to battery millivolts with a divider ratio (x1000), e.g. 5700 = 1:5.7. */
uint32_t phev_v2_power_adc_to_battery_mv(uint32_t adc_mv, uint32_t divider_x1000);

/* Deep-sleep decision. Returns seconds to sleep, or 0 = stay awake.
 * idle_s: seconds since last car/MQTT activity; car_reachable: car WiFi AP seen. */
uint32_t phev_v2_power_sleep_seconds(const phev_v2_power_t *p, uint32_t idle_s, bool car_reachable,
                                     bool hvac_active);

const char *phev_v2_power_state_str(phev_v2_pwr_state_t s);

#ifdef __cplusplus
}
#endif
#endif
