#include "phev_v2_protocol.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------- small bounded string builder ---------- */
typedef struct {
    char *buf;
    size_t len;
    size_t pos;
    bool overflow;
} sb_t;

static void sb_printf(sb_t *sb, const char *fmt, ...)
{
    if (sb->overflow) return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(sb->buf + sb->pos, sb->len - sb->pos, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= sb->len - sb->pos) {
        sb->overflow = true;
        return;
    }
    sb->pos += (size_t)n;
}

static void sb_str(sb_t *sb, const char *s)
{
    if (sb->overflow) return;
    int n = phev_v2_json_escape(s ? s : "", sb->buf + sb->pos, sb->len - sb->pos);
    if (n < 0) {
        sb->overflow = true;
        return;
    }
    sb->pos += (size_t)n;
}

static int sb_finish(sb_t *sb)
{
    if (sb->overflow) {
        sb->buf[0] = '\0';
        return -1;
    }
    return (int)sb->pos;
}

int phev_v2_json_escape(const char *in, char *out, size_t out_len)
{
    if (!in || !out || out_len == 0) return -1;
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p; p++) {
        char tmp[8];
        const char *rep = NULL;
        switch (*p) {
        case '"': rep = "\\\""; break;
        case '\\': rep = "\\\\"; break;
        case '\n': rep = "\\n"; break;
        case '\r': rep = "\\r"; break;
        case '\t': rep = "\\t"; break;
        case '\b': rep = "\\b"; break;
        case '\f': rep = "\\f"; break;
        default:
            if (*p < 0x20) {
                snprintf(tmp, sizeof tmp, "\\u%04x", *p);
                rep = tmp;
            }
        }
        if (rep) {
            size_t rl = strlen(rep);
            if (o + rl >= out_len) { out[0] = '\0'; return -1; }
            memcpy(out + o, rep, rl);
            o += rl;
        } else {
            if (o + 1 >= out_len) { out[0] = '\0'; return -1; }
            out[o++] = (char)*p;
        }
    }
    out[o] = '\0';
    return (int)o;
}

void phev_v2_status_init(phev_v2_status_t *s)
{
    if (!s) return;
    memset(s, 0, sizeof(*s));
    s->battery_percent = -1;
    s->battery12v_mv = -1;
    s->hvac_mode = PHEV_HVAC_OFF;
}

const char *phev_v2_hvac_mode_str(phev_v2_hvac_mode_t m)
{
    switch (m) {
    case PHEV_HVAC_COOL: return "cool";
    case PHEV_HVAC_HEAT: return "heat";
    case PHEV_HVAC_DEFROST: return "defrost";
    default: return "off";
    }
}

#define B(x) ((x) ? "true" : "false")

int phev_v2_status_encode(const phev_v2_status_t *s, char *buf, size_t buf_len)
{
    if (!s || !buf || buf_len == 0) return -1;
    sb_t sb = {buf, buf_len, 0, false};
    buf[0] = '\0';
    sb_printf(&sb, "{\"schemaVersion\":%d,\"status\":{\"dateSync\":\"", PHEV_V2_SCHEMA_VERSION);
    sb_str(&sb, s->date_sync);
    sb_printf(&sb, "\",\"battery\":{\"percent\":");
    if (s->battery_percent >= 0) sb_printf(&sb, "%d", s->battery_percent);
    else sb_printf(&sb, "null");
    sb_printf(&sb, ",\"charging\":%s,\"chargeTimeRemaining\":%d},", B(s->charging), s->charge_time_remaining);
    sb_printf(&sb, "\"hvac\":{\"operating\":%s,\"mode\":\"%s\",\"time\":%d},", B(s->hvac_operating),
              phev_v2_hvac_mode_str(s->hvac_mode), s->hvac_time);
    sb_printf(&sb, "\"battery12vMv\":");
    if (s->battery12v_mv >= 0) sb_printf(&sb, "%d", s->battery12v_mv);
    else sb_printf(&sb, "null");
    sb_printf(&sb, ",\"modem\":{\"rssiDbm\":");
    if (s->modem_rssi_dbm != 0) sb_printf(&sb, "%d", s->modem_rssi_dbm);
    else sb_printf(&sb, "null");
    sb_printf(&sb, ",\"rat\":\"");
    sb_str(&sb, s->modem_rat);
    sb_printf(&sb, "\",\"operator\":\"");
    sb_str(&sb, s->modem_operator);
    sb_printf(&sb, "\"},\"doors\":{\"frontLeft\":%s,\"frontRight\":%s,\"rearLeft\":%s,\"rearRight\":%s,"
                   "\"hood\":%s,\"trunk\":%s,\"locked\":%s},",
              B(s->door_front_left), B(s->door_front_right), B(s->door_rear_left), B(s->door_rear_right),
              B(s->hood), B(s->trunk), B(s->locked));
    sb_printf(&sb, "\"lights\":{\"headlights\":%s,\"parking\":%s,\"hazard\":%s,\"interior\":%s},",
              B(s->light_head), B(s->light_parking), B(s->light_hazard), B(s->light_interior));
    sb_printf(&sb, "\"gps\":{\"lat\":%.6f,\"lon\":%.6f,\"accuracyM\":%.1f,\"fix\":%s}}}", s->gps_lat, s->gps_lon,
              s->gps_accuracy_m, B(s->gps_fix));
    return sb_finish(&sb);
}

/* ---------- minimal bounded JSON reader ---------- */
#define J_MAX_DEPTH 16
typedef struct {
    const char *p;
    const char *end;
} jc_t;

static void j_ws(jc_t *c)
{
    while (c->p < c->end && (*c->p == ' ' || *c->p == '\t' || *c->p == '\n' || *c->p == '\r')) c->p++;
}

static bool j_peek(jc_t *c, char ch)
{
    j_ws(c);
    return c->p < c->end && *c->p == ch;
}

static bool j_eat(jc_t *c, char ch)
{
    if (!j_peek(c, ch)) return false;
    c->p++;
    return true;
}

/* Parse a string; out may be NULL (skip). Truncates silently to out_len-1. */
static bool j_str(jc_t *c, char *out, size_t out_len)
{
    if (!j_eat(c, '"')) return false;
    size_t o = 0;
    while (c->p < c->end) {
        char ch = *c->p++;
        if (ch == '"') {
            if (out && out_len) out[o < out_len ? o : out_len - 1] = '\0';
            return true;
        }
        if ((unsigned char)ch < 0x20) return false;
        if (ch == '\\') {
            if (c->p >= c->end) return false;
            char e = *c->p++;
            switch (e) {
            case 'n': ch = '\n'; break;
            case 't': ch = '\t'; break;
            case 'r': ch = '\r'; break;
            case 'b': ch = '\b'; break;
            case 'f': ch = '\f'; break;
            case '"': case '\\': case '/': ch = e; break;
            case 'u':
                for (int i = 0; i < 4; i++) {
                    if (c->p >= c->end || !isxdigit((unsigned char)*c->p)) return false;
                    c->p++;
                }
                ch = '?';
                break;
            default: return false;
            }
        }
        if (out && o + 1 < out_len) out[o++] = ch;
    }
    return false;
}

static bool j_skip(jc_t *c, int depth);

static bool j_num(jc_t *c, long *v)
{
    j_ws(c);
    const char *s = c->p;
    if (c->p < c->end && (*c->p == '-' || *c->p == '+')) c->p++;
    bool digits = false;
    while (c->p < c->end && (isdigit((unsigned char)*c->p) || *c->p == '.' || *c->p == 'e' || *c->p == 'E' ||
                             *c->p == '-' || *c->p == '+')) {
        if (isdigit((unsigned char)*c->p)) digits = true;
        c->p++;
    }
    if (!digits) return false;
    if (v) {
        char tmp[32];
        size_t n = (size_t)(c->p - s);
        if (n >= sizeof tmp) return false;
        memcpy(tmp, s, n);
        tmp[n] = '\0';
        *v = strtol(tmp, NULL, 10);
    }
    return true;
}

static bool j_lit(jc_t *c, const char *lit)
{
    j_ws(c);
    size_t n = strlen(lit);
    if ((size_t)(c->end - c->p) < n || memcmp(c->p, lit, n) != 0) return false;
    c->p += n;
    return true;
}

static bool j_skip(jc_t *c, int depth)
{
    if (depth > J_MAX_DEPTH) return false;
    j_ws(c);
    if (c->p >= c->end) return false;
    char ch = *c->p;
    if (ch == '"') return j_str(c, NULL, 0);
    if (ch == '{') {
        c->p++;
        if (j_eat(c, '}')) return true;
        do {
            if (!j_str(c, NULL, 0) || !j_eat(c, ':') || !j_skip(c, depth + 1)) return false;
        } while (j_eat(c, ','));
        return j_eat(c, '}');
    }
    if (ch == '[') {
        c->p++;
        if (j_eat(c, ']')) return true;
        do {
            if (!j_skip(c, depth + 1)) return false;
        } while (j_eat(c, ','));
        return j_eat(c, ']');
    }
    if (j_lit(c, "true") || j_lit(c, "false") || j_lit(c, "null")) return true;
    return j_num(c, NULL);
}

static int push_cmd(phev_v2_cmd_list_t *out, const phev_v2_cmd_t *cmd)
{
    if (out->count >= PHEV_V2_MAX_COMMANDS) return PHEV_PARSE_ERR_TOO_MANY;
    out->cmds[out->count++] = *cmd;
    return PHEV_PARSE_OK;
}

static int parse_on_off(jc_t *c, bool *on)
{
    char v[8];
    if (!j_str(c, v, sizeof v)) return PHEV_PARSE_ERR_SYNTAX;
    if (strcmp(v, "on") == 0) { *on = true; return 1; }
    if (strcmp(v, "off") == 0) { *on = false; return 1; }
    return 0; /* unknown value: ignore */
}

static int parse_operation(jc_t *c, phev_v2_cmd_list_t *out)
{
    if (!j_eat(c, '{')) return PHEV_PARSE_ERR_SYNTAX;
    if (j_eat(c, '}')) return PHEV_PARSE_OK;
    do {
        char key[32];
        if (!j_str(c, key, sizeof key) || !j_eat(c, ':')) return PHEV_PARSE_ERR_SYNTAX;
        phev_v2_cmd_t cmd;
        memset(&cmd, 0, sizeof cmd);
        cmd.hvac_time = -1;
        bool on = false;
        int r;
        if (strcmp(key, "airCon") == 0) {
            r = parse_on_off(c, &on);
            if (r < 0) return r;
            if (r) { cmd.type = on ? PHEV_CMD_AIRCON_ON : PHEV_CMD_AIRCON_OFF; }
        } else if (strcmp(key, "headLights") == 0) {
            r = parse_on_off(c, &on);
            if (r < 0) return r;
            if (r) { cmd.type = on ? PHEV_CMD_HEADLIGHTS_ON : PHEV_CMD_HEADLIGHTS_OFF; }
        } else if (strcmp(key, "parkingLights") == 0) {
            r = parse_on_off(c, &on);
            if (r < 0) return r;
            if (r) { cmd.type = on ? PHEV_CMD_PARKING_ON : PHEV_CMD_PARKING_OFF; }
        } else if (!j_skip(c, 2)) {
            return PHEV_PARSE_ERR_SYNTAX;
        }
        if (cmd.type != PHEV_CMD_NONE) {
            r = push_cmd(out, &cmd);
            if (r) return r;
        }
    } while (j_eat(c, ','));
    return j_eat(c, '}') ? PHEV_PARSE_OK : PHEV_PARSE_ERR_SYNTAX;
}

static int parse_update_register(jc_t *c, phev_v2_cmd_list_t *out)
{
    long reg = -1;
    phev_v2_cmd_t cmd;
    memset(&cmd, 0, sizeof cmd);
    cmd.hvac_time = -1;
    if (!j_eat(c, '{')) return PHEV_PARSE_ERR_SYNTAX;
    if (!j_eat(c, '}')) {
        do {
            char key[32];
            if (!j_str(c, key, sizeof key) || !j_eat(c, ':')) return PHEV_PARSE_ERR_SYNTAX;
            if (strcmp(key, "register") == 0) {
                if (!j_num(c, &reg)) return PHEV_PARSE_ERR_SYNTAX;
            } else if (strcmp(key, "value") == 0) {
                if (j_peek(c, '[')) {
                    c->p++;
                    if (!j_eat(c, ']')) {
                        do {
                            long v;
                            if (!j_num(c, &v) || v < 0 || v > 255) return PHEV_PARSE_ERR_SYNTAX;
                            if (cmd.value_count >= PHEV_V2_MAX_REG_VALUES) return PHEV_PARSE_ERR_TOO_MANY;
                            cmd.values[cmd.value_count++] = (uint8_t)v;
                        } while (j_eat(c, ','));
                        if (!j_eat(c, ']')) return PHEV_PARSE_ERR_SYNTAX;
                    }
                } else {
                    long v;
                    if (!j_num(c, &v) || v < 0 || v > 255) return PHEV_PARSE_ERR_SYNTAX;
                    cmd.values[cmd.value_count++] = (uint8_t)v;
                }
            } else if (!j_skip(c, 3)) {
                return PHEV_PARSE_ERR_SYNTAX;
            }
        } while (j_eat(c, ','));
        if (!j_eat(c, '}')) return PHEV_PARSE_ERR_SYNTAX;
    }
    if (reg < 0 || reg > 255 || cmd.value_count == 0) return PHEV_PARSE_ERR_SYNTAX;
    cmd.reg = (uint8_t)reg;
    cmd.type = PHEV_CMD_UPDATE_REGISTER;
    if (reg == 2) {
        switch (cmd.values[0]) {
        case PHEV_V1_HVAC_COOL: cmd.type = PHEV_CMD_HVAC_MODE; cmd.hvac_mode = PHEV_HVAC_COOL; break;
        case PHEV_V1_HVAC_HEAT: cmd.type = PHEV_CMD_HVAC_MODE; cmd.hvac_mode = PHEV_HVAC_HEAT; break;
        case PHEV_V1_HVAC_DEFROST: cmd.type = PHEV_CMD_HVAC_MODE; cmd.hvac_mode = PHEV_HVAC_DEFROST; break;
        default: break;
        }
        if (cmd.type == PHEV_CMD_HVAC_MODE && cmd.value_count > 1) cmd.hvac_time = cmd.values[1];
    }
    return push_cmd(out, &cmd);
}

int phev_v2_parse_commands(const char *json, size_t len, phev_v2_cmd_list_t *out)
{
    if (!json || !out) return PHEV_PARSE_ERR_ARGS;
    memset(out, 0, sizeof(*out));
    jc_t c = {json, json + len};
    bool found = false;
    if (!j_eat(&c, '{')) return PHEV_PARSE_ERR_SYNTAX;
    if (!j_eat(&c, '}')) {
        do {
            char key[32];
            if (!j_str(&c, key, sizeof key) || !j_eat(&c, ':')) return PHEV_PARSE_ERR_SYNTAX;
            if (strcmp(key, "requests") == 0) {
                found = true;
                if (!j_eat(&c, '[')) return PHEV_PARSE_ERR_SYNTAX;
                if (!j_eat(&c, ']')) {
                    do {
                        if (!j_eat(&c, '{')) return PHEV_PARSE_ERR_SYNTAX;
                        if (j_eat(&c, '}')) continue;
                        do {
                            char rk[32];
                            int r;
                            if (!j_str(&c, rk, sizeof rk) || !j_eat(&c, ':')) return PHEV_PARSE_ERR_SYNTAX;
                            if (strcmp(rk, "updateRegister") == 0) r = parse_update_register(&c, out);
                            else if (strcmp(rk, "operation") == 0) r = parse_operation(&c, out);
                            else r = j_skip(&c, 2) ? PHEV_PARSE_OK : PHEV_PARSE_ERR_SYNTAX;
                            if (r) return r;
                        } while (j_eat(&c, ','));
                        if (!j_eat(&c, '}')) return PHEV_PARSE_ERR_SYNTAX;
                    } while (j_eat(&c, ','));
                    if (!j_eat(&c, ']')) return PHEV_PARSE_ERR_SYNTAX;
                }
            } else if (!j_skip(&c, 1)) {
                return PHEV_PARSE_ERR_SYNTAX;
            }
        } while (j_eat(&c, ','));
        if (!j_eat(&c, '}')) return PHEV_PARSE_ERR_SYNTAX;
    }
    j_ws(&c);
    while (c.p < c.end && *c.p == '\0') c.p++; /* tolerate trailing NUL */
    if (c.p != c.end) return PHEV_PARSE_ERR_SYNTAX;
    return found ? PHEV_PARSE_OK : PHEV_PARSE_ERR_NO_REQUESTS;
}

phev_v2_control_t phev_v2_parse_control(const char *payload, size_t len)
{
    if (!payload || len == 0) return PHEV_CTRL_REBOOT;
    const char *s = payload, *e = payload + len;
    while (s < e && (isspace((unsigned char)*s) || *s == '\0')) s++;
    while (e > s && (isspace((unsigned char)e[-1]) || e[-1] == '\0')) e--;
    if (e - s >= 2 && *s == '"' && e[-1] == '"') { s++; e--; }
    size_t n = (size_t)(e - s);
    if (n == 0) return PHEV_CTRL_REBOOT;
    if (n == 8 && memcmp(s, "forceota", 8) == 0) return PHEV_CTRL_FORCE_OTA;
    if (n == 5 && memcmp(s, "sleep", 5) == 0) return PHEV_CTRL_SLEEP;
    return PHEV_CTRL_UNKNOWN;
}

int phev_v2_reg29_to_percent(int raw)
{
    if (raw <= 5 || raw >= 95) return -1;
    return (int)((raw * 1.1364) - 6.8182);
}

int phev_v2_topic(char *buf, size_t len, const char *prefix, const char *device_id, const char *suffix)
{
    if (!buf || len == 0 || !prefix || !device_id || !suffix) return -1;
    int n = snprintf(buf, len, "%s/%s/%s", prefix, device_id, suffix);
    if (n < 0 || (size_t)n >= len) { buf[0] = '\0'; return -1; }
    return n;
}

static const struct {
    const char *component;
    const char *object;
    const char *name;
} k_disc[PHEV_DISC_COUNT] = {
    {"sensor", "battery", "Battery"},
    {"sensor", "battery_12v", "12V battery"},
    {"sensor", "hvac_mode", "HVAC mode"},
    {"binary_sensor", "charging", "Charging"},
    {"binary_sensor", "connectivity", "Connectivity"},
};

int phev_v2_discovery_topic(char *buf, size_t len, const char *disc_prefix, const char *device_id,
                            phev_v2_disc_kind_t kind)
{
    if (!buf || len == 0 || !device_id || (unsigned)kind >= PHEV_DISC_COUNT) return -1;
    int n = snprintf(buf, len, "%s/%s/phev_%s_%s/config", disc_prefix ? disc_prefix : "homeassistant",
                     k_disc[kind].component, device_id, k_disc[kind].object);
    if (n < 0 || (size_t)n >= len) { buf[0] = '\0'; return -1; }
    return n;
}

int phev_v2_discovery_payload(char *buf, size_t len, const char *topic_prefix, const char *device_id,
                              const char *fw_version, phev_v2_disc_kind_t kind)
{
    if (!buf || len == 0 || !topic_prefix || !device_id || (unsigned)kind >= PHEV_DISC_COUNT) return -1;
    sb_t sb = {buf, len, 0, false};
    buf[0] = '\0';
    char status_t[160], avail_t[160];
    if (phev_v2_topic(status_t, sizeof status_t, topic_prefix, device_id, "status") < 0) return -1;
    if (phev_v2_topic(avail_t, sizeof avail_t, topic_prefix, device_id, "availability") < 0) return -1;
    sb_printf(&sb, "{\"name\":\"%s\",\"unique_id\":\"phev_", k_disc[kind].name);
    sb_str(&sb, device_id);
    sb_printf(&sb, "_%s\",", k_disc[kind].object);
    switch (kind) {
    case PHEV_DISC_BATTERY:
        sb_printf(&sb, "\"state_topic\":\"");
        sb_str(&sb, status_t);
        sb_printf(&sb, "\",\"value_template\":\"{{ value_json.status.battery.percent }}\","
                       "\"unit_of_measurement\":\"%%\",\"device_class\":\"battery\",\"state_class\":\"measurement\",");
        break;
    case PHEV_DISC_BATTERY_12V:
        sb_printf(&sb, "\"state_topic\":\"");
        sb_str(&sb, status_t);
        sb_printf(&sb, "\",\"value_template\":\"{{ (value_json.status.battery12vMv | float(0) / 1000) | round(2) }}\","
                       "\"unit_of_measurement\":\"V\",\"device_class\":\"voltage\",\"state_class\":\"measurement\",");
        break;
    case PHEV_DISC_HVAC_MODE:
        sb_printf(&sb, "\"state_topic\":\"");
        sb_str(&sb, status_t);
        sb_printf(&sb, "\",\"value_template\":\"{{ value_json.status.hvac.mode }}\",\"icon\":\"mdi:air-conditioner\",");
        break;
    case PHEV_DISC_CHARGING:
        sb_printf(&sb, "\"state_topic\":\"");
        sb_str(&sb, status_t);
        sb_printf(&sb, "\",\"value_template\":\"{{ 'ON' if value_json.status.battery.charging else 'OFF' }}\","
                       "\"device_class\":\"battery_charging\",");
        break;
    case PHEV_DISC_CONNECTIVITY:
        sb_printf(&sb, "\"state_topic\":\"");
        sb_str(&sb, avail_t);
        sb_printf(&sb, "\",\"payload_on\":\"online\",\"payload_off\":\"offline\",\"device_class\":\"connectivity\","
                       "\"entity_category\":\"diagnostic\",");
        break;
    default:
        return -1;
    }
    if (kind != PHEV_DISC_CONNECTIVITY) {
        sb_printf(&sb, "\"availability_topic\":\"");
        sb_str(&sb, avail_t);
        sb_printf(&sb, "\",");
    }
    sb_printf(&sb, "\"device\":{\"identifiers\":[\"phev_");
    sb_str(&sb, device_id);
    sb_printf(&sb, "\"],\"name\":\"PHEV ");
    sb_str(&sb, device_id);
    sb_printf(&sb, "\",\"manufacturer\":\"phev-remote\",\"model\":\"phev-ttgo v2\",\"sw_version\":\"");
    sb_str(&sb, fw_version ? fw_version : "");
    sb_printf(&sb, "\"}}");
    return sb_finish(&sb);
}

/* ---------- modem helpers ---------- */
bool phev_v2_parse_csq(const char *resp, int *rssi_dbm)
{
    if (!resp || !rssi_dbm) return false;
    const char *p = strstr(resp, "+CSQ:");
    if (!p) return false;
    int rssi = -1, ber = -1;
    if (sscanf(p, "+CSQ: %d,%d", &rssi, &ber) < 1) return false;
    if (rssi < 0 || rssi > 31) return false; /* 99 = unknown */
    *rssi_dbm = -113 + 2 * rssi;
    return true;
}

bool phev_v2_parse_cpsi(const char *resp, char *rat, size_t rat_len)
{
    if (!resp || !rat || rat_len == 0) return false;
    const char *p = strstr(resp, "+CPSI:");
    if (!p) return false;
    p += 6;
    while (*p == ' ') p++;
    size_t n = 0;
    while (p[n] && p[n] != ',' && p[n] != '\r' && p[n] != '\n') n++;
    if (n == 0 || n >= rat_len) return false;
    if (n == 10 && strncmp(p, "NO SERVICE", 10) == 0) return false;
    memcpy(rat, p, n);
    rat[n] = '\0';
    return true;
}

bool phev_v2_parse_cops(const char *resp, char *op, size_t op_len)
{
    if (!resp || !op || op_len == 0) return false;
    const char *p = strstr(resp, "+COPS:");
    if (!p) return false;
    const char *q1 = strchr(p, '"');
    if (!q1) return false;
    const char *q2 = strchr(q1 + 1, '"');
    if (!q2) return false;
    size_t n = (size_t)(q2 - q1 - 1);
    if (n == 0 || n >= op_len) return false;
    memcpy(op, q1 + 1, n);
    op[n] = '\0';
    return true;
}

static double nmea_to_deg(const char *s)
{
    double v = atof(s);
    int deg = (int)(v / 100);
    return deg + (v - deg * 100) / 60.0;
}

bool phev_v2_parse_cgnssinfo(const char *resp, double *lat, double *lon, double *accuracy_m)
{
    if (!resp || !lat || !lon) return false;
    const char *p = strstr(resp, "+CGNSSINFO:");
    if (!p) return false;
    p += 11;
    char tok[24][20];
    int nt = 0;
    while (nt < 24) {
        while (*p == ' ') p++;
        size_t n = 0;
        while (p[n] && p[n] != ',' && p[n] != '\r' && p[n] != '\n') n++;
        size_t cp = n < 19 ? n : 19;
        memcpy(tok[nt], p, cp);
        tok[nt][cp] = '\0';
        nt++;
        p += n;
        if (*p != ',') break;
        p++;
    }
    for (int i = 0; i + 3 < nt; i++) {
        bool ns = strcmp(tok[i + 1], "N") == 0 || strcmp(tok[i + 1], "S") == 0;
        bool ew = strcmp(tok[i + 3], "E") == 0 || strcmp(tok[i + 3], "W") == 0;
        if (ns && ew && tok[i][0] && tok[i + 2][0]) {
            *lat = nmea_to_deg(tok[i]) * (tok[i + 1][0] == 'S' ? -1 : 1);
            *lon = nmea_to_deg(tok[i + 2]) * (tok[i + 3][0] == 'W' ? -1 : 1);
            if (accuracy_m) {
                *accuracy_m = 0.0;
                if (i + 10 < nt && tok[i + 10][0]) *accuracy_m = atof(tok[i + 10]) * 5.0; /* HDOP * 5 m */
            }
            return true;
        }
    }
    return false; /* no fix (empty fields) */
}
