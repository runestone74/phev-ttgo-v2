/*
 * phev_v2_config - runtime configuration (stored in NVS on target).
 */
#ifndef PHEV_V2_CONFIG_H
#define PHEV_V2_CONFIG_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PHEV_NET_LTE = 0,   /* cellular PPP uplink, STA on car WiFi */
    PHEV_NET_WIFI_ONLY, /* home WiFi uplink (optionally alternating with car WiFi) */
    PHEV_NET_MESHTASTIC, /* no IP uplink: stay on car WiFi, talk to a Meshtastic node over UART */
} phev_v2_net_mode_t;

typedef struct {
    phev_v2_net_mode_t net_mode;
    char device_id[32];
    char car_ssid[33];
    char car_pass[65];
    char home_ssid[33];
    char home_pass[65];
    char apn[64];
    char mqtt_uri[128];
    char mqtt_user[64];
    char mqtt_pass[64];
    char topic_prefix[64];
    char ota_url[192];
    uint32_t low_12v_sleep_mv;
    uint32_t critical_12v_mv;
    uint32_t idle_sleep_s;
    bool ha_discovery;
    char mesh_pin[17];             /* optional command PIN (Meshtastic), empty = disabled */
    uint32_t mesh_status_interval_s; /* periodic "PHEV S" line, default 300 */
} phev_v2_config_t;

/* Validation error bits */
#define PHEV_CFG_OK 0u
#define PHEV_CFG_ERR_DEVICE_ID (1u << 0)
#define PHEV_CFG_ERR_CAR_SSID (1u << 1)
#define PHEV_CFG_ERR_HOME_SSID (1u << 2)
#define PHEV_CFG_ERR_APN (1u << 3)
#define PHEV_CFG_ERR_MQTT_URI (1u << 4)
#define PHEV_CFG_ERR_PREFIX (1u << 5)
#define PHEV_CFG_ERR_12V (1u << 6)
#define PHEV_CFG_ERR_OTA_URL (1u << 7)
#define PHEV_CFG_ERR_PASS (1u << 8)
#define PHEV_CFG_ERR_IDLE (1u << 9)
#define PHEV_CFG_ERR_MESH (1u << 10)
#define PHEV_CFG_ERR_NULL (1u << 31)

void phev_v2_config_default(phev_v2_config_t *cfg);
uint32_t phev_v2_config_validate(const phev_v2_config_t *cfg);
/* Human readable message for the lowest error bit set. */
const char *phev_v2_config_error_str(uint32_t errors);
/* Bounded copy that always NUL-terminates. Returns false if truncated. */
bool phev_v2_strlcpy(char *dst, const char *src, unsigned dst_len);

#ifdef __cplusplus
}
#endif
#endif
