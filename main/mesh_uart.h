/* Meshtastic Serial Module (TEXTMSG) transport over a 3-wire UART. */
#pragma once
#include "esp_err.h"

esp_err_t mesh_uart_start(void);
/* Send a fresh "PHEV S ..." line now. */
void mesh_uart_send_status(void);
