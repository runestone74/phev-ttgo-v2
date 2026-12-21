/* 12 V car battery measurement through a resistor divider on an ADC pin. */
#pragma once
#include <stdint.h>
#include "esp_err.h"

esp_err_t power_adc_init(void);
/* Returns battery millivolts, or -1 if the ADC is disabled/unavailable. */
int power_adc_read_battery_mv(void);
