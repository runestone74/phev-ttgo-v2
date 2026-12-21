#include "mesh_uart.h"

#include "sdkconfig.h"
#if CONFIG_PHEV_BOARD_MESHTASTIC_UART
#include <string.h>
#include "app_state.h"
#include "car_wifi.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "phev_v2_mesh.h"

#define MESH_PORT ((uart_port_t)CONFIG_PHEV_MESH_UART_PORT)
static const char *TAG = "mesh";

static void send_line(const char *s, int n)
{
    if (n > 0) uart_write_bytes(MESH_PORT, s, (size_t)n);
}

void mesh_uart_send_status(void)
{
    phev_v2_status_t st;
    app_status_snapshot(&st);
    char buf[PHEV_MESH_MAX_LINE];
    send_line(buf, phev_v2_mesh_encode_status(&st, buf, sizeof buf));
}

static void ack(const char *cmd, const char *err)
{
    char buf[PHEV_MESH_MAX_LINE];
    send_line(buf, phev_v2_mesh_encode_ack(cmd, err, buf, sizeof buf));
}

static void handle_line(const char *line)
{
    phev_v2_mesh_cmd_t cmd;
    phev_v2_mesh_result_t r = phev_v2_mesh_parse_line(line, g_cfg.mesh_pin, &cmd);
    if (r == PHEV_MESH_IGNORED) return;
    ESP_LOGI(TAG, "cmd '%s' result %d", cmd.name, (int)r);
    if (r != PHEV_MESH_OK) {
        ack(cmd.name, phev_v2_mesh_result_err(r));
        return;
    }
    app_mark_activity();
    if (phev_v2_mesh_needs_car(cmd.kind)) {
        if (!car_wifi_reachable()) {
            ack(cmd.name, "car");
            return;
        }
        car_wifi_submit(&cmd.car);
        ack(cmd.name, NULL);
        return;
    }
    switch (cmd.kind) {
    case PHEV_MESH_CMD_STATUS: mesh_uart_send_status(); break;
    case PHEV_MESH_CMD_REBOOT: ack(cmd.name, NULL); app_request(APP_REQ_REBOOT); break;
    case PHEV_MESH_CMD_SLEEP: ack(cmd.name, NULL); app_request(APP_REQ_SLEEP); break;
    default: ack(cmd.name, "badcmd"); break;
    }
}

static void mesh_task(void *arg)
{
    (void)arg;
    char line[256];
    size_t n = 0;
    bool overflow = false;
    uint8_t rx[64];
    int64_t last = esp_timer_get_time();
    for (;;) {
        int got = uart_read_bytes(MESH_PORT, rx, sizeof rx, pdMS_TO_TICKS(200));
        for (int i = 0; i < got; i++) {
            char c = (char)rx[i];
            if (c == '\n' || c == '\r') {
                if (n && !overflow) {
                    line[n] = '\0';
                    handle_line(line);
                }
                n = 0;
                overflow = false;
            } else if (n + 1 < sizeof line) {
                line[n++] = c;
            } else {
                overflow = true;
            }
        }
        int64_t now = esp_timer_get_time();
        if (now - last >= (int64_t)g_cfg.mesh_status_interval_s * 1000000LL) {
            last = now;
            mesh_uart_send_status();
        }
    }
}

esp_err_t mesh_uart_start(void)
{
    uart_config_t uc = {
        .baud_rate = CONFIG_PHEV_MESH_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t err = uart_driver_install(MESH_PORT, 1024, 1024, 0, NULL, 0);
    if (err != ESP_OK) return err;
    err = uart_param_config(MESH_PORT, &uc);
    if (err != ESP_OK) return err;
    err = uart_set_pin(MESH_PORT, CONFIG_PHEV_MESH_TX_GPIO, CONFIG_PHEV_MESH_RX_GPIO, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err != ESP_OK) return err;
    ESP_LOGI(TAG, "Meshtastic UART%d @%d baud, TX %d RX %d", CONFIG_PHEV_MESH_UART_PORT, CONFIG_PHEV_MESH_BAUD,
             CONFIG_PHEV_MESH_TX_GPIO, CONFIG_PHEV_MESH_RX_GPIO);
    return xTaskCreate(mesh_task, "mesh_uart", 4096, NULL, 5, NULL) == pdPASS ? ESP_OK : ESP_FAIL;
}
#else
esp_err_t mesh_uart_start(void) { return ESP_ERR_NOT_SUPPORTED; }
void mesh_uart_send_status(void) {}
#endif
