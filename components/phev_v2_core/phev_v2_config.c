#include "phev_v2_config.h"

#include <ctype.h>
#include <string.h>

bool phev_v2_strlcpy(char *dst, const char *src, unsigned dst_len)
{
    if (!dst || dst_len == 0) return false;
    if (!src) src = "";
    size_t n = strlen(src);
    bool ok = n < dst_len;
    if (!ok) n = dst_len - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
    return ok;
}

void phev_v2_config_default(phev_v2_config_t *cfg)
{
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->net_mode = PHEV_NET_LTE;
    phev_v2_strlcpy(cfg->device_id, "demo", sizeof cfg->device_id);
    phev_v2_strlcpy(cfg->apn, "YOUR_APN", sizeof cfg->apn);
    phev_v2_strlcpy(cfg->mqtt_uri, "mqtts://broker.example.com:8883", sizeof cfg->mqtt_uri);
    phev_v2_strlcpy(cfg->topic_prefix, "/ttgo/devices", sizeof cfg->topic_prefix);
    cfg->low_12v_sleep_mv = 11800;
    cfg->critical_12v_mv = 11400;
    cfg->idle_sleep_s = 600;
    cfg->ha_discovery = true;
    cfg->mesh_status_interval_s = 300;
}

static bool valid_id(const char *s)
{
    size_t n = strlen(s);
    if (n == 0 || n > 31) return false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (!(isalnum(c) || c == '_' || c == '-')) return false;
    }
    return true;
}

static bool starts(const char *s, const char *p) { return strncmp(s, p, strlen(p)) == 0; }

static bool valid_wpa_pass(const char *p)
{
    size_t n = strlen(p);
    return n == 0 || (n >= 8 && n <= 64);
}

uint32_t phev_v2_config_validate(const phev_v2_config_t *cfg)
{
    if (!cfg) return PHEV_CFG_ERR_NULL;
    uint32_t e = 0;
    if (!valid_id(cfg->device_id)) e |= PHEV_CFG_ERR_DEVICE_ID;
    if (cfg->car_ssid[0] == '\0' || strlen(cfg->car_ssid) > 32) e |= PHEV_CFG_ERR_CAR_SSID;
    if (cfg->net_mode == PHEV_NET_WIFI_ONLY) {
        if (cfg->home_ssid[0] == '\0' || strlen(cfg->home_ssid) > 32) e |= PHEV_CFG_ERR_HOME_SSID;
    } else if (cfg->net_mode == PHEV_NET_LTE) {
        if (cfg->apn[0] == '\0') e |= PHEV_CFG_ERR_APN;
    } else if (cfg->net_mode == PHEV_NET_MESHTASTIC) {
        const char *z = memchr(cfg->mesh_pin, 0, sizeof cfg->mesh_pin);
        size_t pn = z ? (size_t)(z - cfg->mesh_pin) : sizeof cfg->mesh_pin;
        if (pn >= sizeof cfg->mesh_pin) e |= PHEV_CFG_ERR_MESH;
        for (size_t i = 0; i < pn; i++) {
            if (!isalnum((unsigned char)cfg->mesh_pin[i])) e |= PHEV_CFG_ERR_MESH;
        }
        if (cfg->mesh_status_interval_s < 30 || cfg->mesh_status_interval_s > 86400) e |= PHEV_CFG_ERR_MESH;
    } else {
        e |= PHEV_CFG_ERR_APN;
    }
    if (!valid_wpa_pass(cfg->car_pass) || !valid_wpa_pass(cfg->home_pass)) e |= PHEV_CFG_ERR_PASS;
    const char *u = cfg->mqtt_uri;
    const char *schemes[] = {"mqtt://", "mqtts://", "ws://", "wss://"};
    bool sch = false;
    for (unsigned i = 0; i < 4; i++) {
        if (starts(u, schemes[i]) && strlen(u) > strlen(schemes[i])) sch = true;
    }
    if (!sch && cfg->net_mode != PHEV_NET_MESHTASTIC) e |= PHEV_CFG_ERR_MQTT_URI;
    size_t pl = strlen(cfg->topic_prefix);
    if (pl == 0 || cfg->topic_prefix[pl - 1] == '/' || strpbrk(cfg->topic_prefix, "+# ")) e |= PHEV_CFG_ERR_PREFIX;
    if (cfg->critical_12v_mv >= cfg->low_12v_sleep_mv || cfg->critical_12v_mv < 10500 ||
        cfg->low_12v_sleep_mv > 13000)
        e |= PHEV_CFG_ERR_12V;
    if (cfg->ota_url[0] != '\0' && !starts(cfg->ota_url, "https://")) e |= PHEV_CFG_ERR_OTA_URL;
    if (cfg->idle_sleep_s < 60 || cfg->idle_sleep_s > 86400) e |= PHEV_CFG_ERR_IDLE;
    return e;
}

const char *phev_v2_config_error_str(uint32_t e)
{
    if (e == 0) return "ok";
    if (e & PHEV_CFG_ERR_NULL) return "no config";
    if (e & PHEV_CFG_ERR_DEVICE_ID) return "device_id must be 1-31 chars [A-Za-z0-9_-]";
    if (e & PHEV_CFG_ERR_CAR_SSID) return "car WiFi SSID required (REMOTE...)";
    if (e & PHEV_CFG_ERR_HOME_SSID) return "home WiFi SSID required in WiFi-only mode";
    if (e & PHEV_CFG_ERR_APN) return "APN required in LTE mode";
    if (e & PHEV_CFG_ERR_MQTT_URI) return "MQTT URI must start with mqtt://, mqtts://, ws:// or wss://";
    if (e & PHEV_CFG_ERR_PREFIX) return "topic prefix must be non-empty, no trailing '/', no wildcards";
    if (e & PHEV_CFG_ERR_12V) return "12V thresholds: 10500 <= critical < low <= 13000 mV";
    if (e & PHEV_CFG_ERR_OTA_URL) return "OTA URL must use https://";
    if (e & PHEV_CFG_ERR_PASS) return "WiFi passwords must be empty or 8-64 chars";
    if (e & PHEV_CFG_ERR_IDLE) return "idle sleep must be 60-86400 s";
    if (e & PHEV_CFG_ERR_MESH) return "mesh PIN: 0-16 chars [A-Za-z0-9]; mesh status interval 30-86400 s";
    return "invalid config";
}
