/*
 * phev_v2_protocol - pure C (host-testable) MQTT contract for phev-ttgo v2.
 * Shared with phev-hass-v2. No dynamic allocation.
 */
#ifndef PHEV_V2_PROTOCOL_H
#define PHEV_V2_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PHEV_V2_SCHEMA_VERSION 2
#define PHEV_V2_MAX_COMMANDS 8
#define PHEV_V2_MAX_REG_VALUES 8

typedef enum {
    PHEV_HVAC_OFF = 0,
    PHEV_HVAC_COOL,
    PHEV_HVAC_HEAT,
    PHEV_HVAC_DEFROST,
} phev_v2_hvac_mode_t;

/* Legacy register-2 values used by v1 and phev-hass. */
#define PHEV_V1_HVAC_COOL 33
#define PHEV_V1_HVAC_HEAT 34
#define PHEV_V1_HVAC_DEFROST 35

typedef struct {
    char date_sync[32];           /* ISO-8601 UTC, e.g. 2026-12-21T16:00:00Z */
    int battery_percent;          /* -1 = unknown (encoded as null) */
    bool charging;
    int charge_time_remaining;    /* minutes */
    bool hvac_operating;
    phev_v2_hvac_mode_t hvac_mode;
    int hvac_time;                /* minutes */
    int battery12v_mv;            /* -1 = unknown */
    int modem_rssi_dbm;           /* 0 = unknown (encoded as null) */
    char modem_rat[12];           /* "LTE", "WIFI", ... */
    char modem_operator[32];
    bool door_front_left, door_front_right, door_rear_left, door_rear_right;
    bool hood, trunk, locked;
    bool light_head, light_parking, light_hazard, light_interior;
    double gps_lat, gps_lon, gps_accuracy_m;
    bool gps_fix;
} phev_v2_status_t;

void phev_v2_status_init(phev_v2_status_t *s);
const char *phev_v2_hvac_mode_str(phev_v2_hvac_mode_t m);

/* Encode status JSON. Returns length (excluding NUL) or -1 if buf too small / bad args.
 * On failure buf is set to an empty string when buf_len > 0. */
int phev_v2_status_encode(const phev_v2_status_t *s, char *buf, size_t buf_len);

/* JSON string escaping. Returns written length or -1 on overflow. */
int phev_v2_json_escape(const char *in, char *out, size_t out_len);

typedef enum {
    PHEV_CMD_NONE = 0,
    PHEV_CMD_AIRCON_ON,
    PHEV_CMD_AIRCON_OFF,
    PHEV_CMD_HVAC_MODE,        /* register 2 = 33/34/35 */
    PHEV_CMD_HEADLIGHTS_ON,
    PHEV_CMD_HEADLIGHTS_OFF,
    PHEV_CMD_PARKING_ON,
    PHEV_CMD_PARKING_OFF,
    PHEV_CMD_UPDATE_REGISTER,  /* any other register, passed through raw */
} phev_v2_cmd_type_t;

typedef struct {
    phev_v2_cmd_type_t type;
    phev_v2_hvac_mode_t hvac_mode;  /* for PHEV_CMD_HVAC_MODE */
    int hvac_time;                  /* optional 2nd value of register 2, -1 if absent */
    uint8_t reg;
    uint8_t values[PHEV_V2_MAX_REG_VALUES];
    size_t value_count;
} phev_v2_cmd_t;

typedef struct {
    size_t count;
    phev_v2_cmd_t cmds[PHEV_V2_MAX_COMMANDS];
} phev_v2_cmd_list_t;

#define PHEV_PARSE_OK 0
#define PHEV_PARSE_ERR_ARGS -1
#define PHEV_PARSE_ERR_SYNTAX -2
#define PHEV_PARSE_ERR_NO_REQUESTS -3
#define PHEV_PARSE_ERR_TOO_MANY -4

/* Parse a legacy v1 / v2 "commands" payload (not necessarily NUL-terminated). */
int phev_v2_parse_commands(const char *json, size_t len, phev_v2_cmd_list_t *out);

typedef enum {
    PHEV_CTRL_UNKNOWN = 0,
    PHEV_CTRL_REBOOT,     /* empty payload */
    PHEV_CTRL_FORCE_OTA,  /* "forceota" */
    PHEV_CTRL_SLEEP,      /* "sleep" */
} phev_v2_control_t;

phev_v2_control_t phev_v2_parse_control(const char *payload, size_t len);

/* v1 register-29 formula: raw in (5,95) -> (int)(raw*1.1364-6.8182); otherwise -1. */
int phev_v2_reg29_to_percent(int raw);

/* "<prefix>/<id>/<suffix>". Returns length or -1. */
int phev_v2_topic(char *buf, size_t len, const char *prefix, const char *device_id, const char *suffix);

typedef enum {
    PHEV_DISC_BATTERY = 0,
    PHEV_DISC_BATTERY_12V,
    PHEV_DISC_HVAC_MODE,
    PHEV_DISC_CHARGING,
    PHEV_DISC_CONNECTIVITY,
    PHEV_DISC_COUNT
} phev_v2_disc_kind_t;

/* Discovery config topic, e.g. homeassistant/sensor/phev_demo_battery/config */
int phev_v2_discovery_topic(char *buf, size_t len, const char *disc_prefix, const char *device_id,
                            phev_v2_disc_kind_t kind);
/* Discovery config JSON payload. Returns length or -1. */
int phev_v2_discovery_payload(char *buf, size_t len, const char *topic_prefix, const char *device_id,
                              const char *fw_version, phev_v2_disc_kind_t kind);

/* Modem response helpers (SIM7670G / A7670E). Return true on success. */
bool phev_v2_parse_csq(const char *resp, int *rssi_dbm);
bool phev_v2_parse_cpsi(const char *resp, char *rat, size_t rat_len);
bool phev_v2_parse_cops(const char *resp, char *op, size_t op_len);
bool phev_v2_parse_cgnssinfo(const char *resp, double *lat, double *lon, double *accuracy_m);

#ifdef __cplusplus
}
#endif
#endif
