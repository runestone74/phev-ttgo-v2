#include "power_adc.h"

#include <stdbool.h>
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "phev_v2_power.h"
#include "sdkconfig.h"

static const char *TAG = "12v";
static adc_oneshot_unit_handle_t s_unit;
static adc_channel_t s_chan;
static adc_cali_handle_t s_cali;
static bool s_ready;

esp_err_t power_adc_init(void)
{
#if CONFIG_PHEV_12V_ADC_GPIO < 0
    return ESP_ERR_NOT_SUPPORTED;
#else
    adc_unit_t unit;
    esp_err_t err = adc_oneshot_io_to_channel(CONFIG_PHEV_12V_ADC_GPIO, &unit, &s_chan);
    if (err != ESP_OK) return err;
    adc_oneshot_unit_init_cfg_t ucfg = {.unit_id = unit};
    err = adc_oneshot_new_unit(&ucfg, &s_unit);
    if (err != ESP_OK) return err;
    adc_oneshot_chan_cfg_t ccfg = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT};
    err = adc_oneshot_config_channel(s_unit, s_chan, &ccfg);
    if (err != ESP_OK) return err;
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_curve_fitting_config_t cc = {.unit_id = unit, .chan = s_chan, .atten = ADC_ATTEN_DB_12,
                                          .bitwidth = ADC_BITWIDTH_DEFAULT};
    if (adc_cali_create_scheme_curve_fitting(&cc, &s_cali) != ESP_OK) s_cali = NULL;
#elif ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    adc_cali_line_fitting_config_t lc = {.unit_id = unit, .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT};
    if (adc_cali_create_scheme_line_fitting(&lc, &s_cali) != ESP_OK) s_cali = NULL;
#endif
    s_ready = true;
    ESP_LOGI(TAG, "12V monitor on GPIO%d (cal=%s)", CONFIG_PHEV_12V_ADC_GPIO, s_cali ? "yes" : "no");
    return ESP_OK;
#endif
}

int power_adc_read_battery_mv(void)
{
    if (!s_ready) return -1;
    int sum = 0, n = 0;
    for (int i = 0; i < 16; i++) {
        int raw = 0, mv = 0;
        if (adc_oneshot_read(s_unit, s_chan, &raw) != ESP_OK) continue;
        if (s_cali && adc_cali_raw_to_voltage(s_cali, raw, &mv) == ESP_OK) sum += mv;
        else sum += raw * 3100 / 4095;
        n++;
    }
    if (n == 0) return -1;
    return (int)phev_v2_power_adc_to_battery_mv((uint32_t)(sum / n), CONFIG_PHEV_12V_DIVIDER_X1000);
}
