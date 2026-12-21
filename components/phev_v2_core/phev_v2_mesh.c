#include "phev_v2_mesh.h"

#include <stdio.h>
#include <string.h>

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

int phev_v2_mesh_encode_status(const phev_v2_status_t *st, char *buf, size_t cap)
{
    if (!buf || cap == 0) return -1;
    buf[0] = '\0';
    if (!st) return -1;
    char bat[8], v12[8];
    if (st->battery_percent < 0) snprintf(bat, sizeof bat, "?");
    else snprintf(bat, sizeof bat, "%d", clampi(st->battery_percent, 0, 100));
    if (st->battery12v_mv < 0) snprintf(v12, sizeof v12, "?");
    else snprintf(v12, sizeof v12, "%d", clampi(st->battery12v_mv, 0, 99999));
    int n = snprintf(buf, cap, "PHEV S bat=%s chg=%d rem=%d hvac=%d mode=%s t=%d v12=%s lk=%d\n", bat,
                     st->charging ? 1 : 0, clampi(st->charge_time_remaining, 0, 9999), st->hvac_operating ? 1 : 0,
                     phev_v2_hvac_mode_str(st->hvac_mode), clampi(st->hvac_time, 0, 9999), v12, st->locked ? 1 : 0);
    if (n < 0 || (size_t)n >= cap || n >= PHEV_MESH_MAX_LINE) {
        buf[0] = '\0';
        return -1;
    }
    return n;
}

int phev_v2_mesh_encode_ack(const char *cmd, const char *err, char *buf, size_t cap)
{
    if (!buf || cap == 0) return -1;
    buf[0] = '\0';
    char c[PHEV_MESH_CMD_NAME_LEN];
    size_t k = 0;
    for (const char *p = cmd ? cmd : ""; *p && k + 1 < sizeof c; p++) {
        unsigned char ch = (unsigned char)*p;
        if (ch > 32 && ch < 127) c[k++] = (char)ch;
    }
    c[k] = '\0';
    if (!k) strcpy(c, "?");
    int n = (err && err[0]) ? snprintf(buf, cap, "PHEV A %s err=%s\n", c, err) : snprintf(buf, cap, "PHEV A %s ok\n", c);
    if (n < 0 || (size_t)n >= cap || n >= PHEV_MESH_MAX_LINE) {
        buf[0] = '\0';
        return -1;
    }
    return n;
}

static const struct {
    const char *tok;
    phev_v2_mesh_kind_t kind;
} k_cmds[] = {
    {"heat", PHEV_MESH_CMD_HEAT},           {"cool", PHEV_MESH_CMD_COOL},
    {"defrost", PHEV_MESH_CMD_DEFROST},     {"off", PHEV_MESH_CMD_OFF},
    {"lights=on", PHEV_MESH_CMD_LIGHTS_ON}, {"lights=off", PHEV_MESH_CMD_LIGHTS_OFF},
    {"parking=on", PHEV_MESH_CMD_PARKING_ON}, {"parking=off", PHEV_MESH_CMD_PARKING_OFF},
    {"status", PHEV_MESH_CMD_STATUS},       {"reboot", PHEV_MESH_CMD_REBOOT},
    {"sleep", PHEV_MESH_CMD_SLEEP},
};

static void add(phev_v2_cmd_list_t *l, phev_v2_cmd_type_t t, phev_v2_hvac_mode_t m)
{
    if (l->count >= PHEV_V2_MAX_COMMANDS) return;
    phev_v2_cmd_t *c = &l->cmds[l->count++];
    memset(c, 0, sizeof *c);
    c->type = t;
    c->hvac_mode = m;
    c->hvac_time = -1;
}

static void build_car(phev_v2_mesh_cmd_t *o)
{
    phev_v2_cmd_list_t *l = &o->car;
    switch (o->kind) {
    case PHEV_MESH_CMD_HEAT: add(l, PHEV_CMD_HVAC_MODE, PHEV_HVAC_HEAT); add(l, PHEV_CMD_AIRCON_ON, PHEV_HVAC_HEAT); break;
    case PHEV_MESH_CMD_COOL: add(l, PHEV_CMD_HVAC_MODE, PHEV_HVAC_COOL); add(l, PHEV_CMD_AIRCON_ON, PHEV_HVAC_COOL); break;
    case PHEV_MESH_CMD_DEFROST: add(l, PHEV_CMD_HVAC_MODE, PHEV_HVAC_DEFROST); add(l, PHEV_CMD_AIRCON_ON, PHEV_HVAC_DEFROST); break;
    case PHEV_MESH_CMD_OFF: add(l, PHEV_CMD_AIRCON_OFF, PHEV_HVAC_OFF); break;
    case PHEV_MESH_CMD_LIGHTS_ON: add(l, PHEV_CMD_HEADLIGHTS_ON, PHEV_HVAC_OFF); break;
    case PHEV_MESH_CMD_LIGHTS_OFF: add(l, PHEV_CMD_HEADLIGHTS_OFF, PHEV_HVAC_OFF); break;
    case PHEV_MESH_CMD_PARKING_ON: add(l, PHEV_CMD_PARKING_ON, PHEV_HVAC_OFF); break;
    case PHEV_MESH_CMD_PARKING_OFF: add(l, PHEV_CMD_PARKING_OFF, PHEV_HVAC_OFF); break;
    default: break;
    }
}

bool phev_v2_mesh_needs_car(phev_v2_mesh_kind_t k) { return k >= PHEV_MESH_CMD_HEAT && k <= PHEV_MESH_CMD_PARKING_OFF; }

const char *phev_v2_mesh_result_err(phev_v2_mesh_result_t r)
{
    return r == PHEV_MESH_BAD_PIN ? "pin" : (r == PHEV_MESH_BAD_CMD ? "badcmd" : NULL);
}

static size_t next_tok(const char **p, char *dst, size_t cap)
{
    while (**p == ' ' || **p == '\t') (*p)++;
    size_t n = 0, k = 0;
    while ((*p)[n] && (*p)[n] != ' ' && (*p)[n] != '\t' && (*p)[n] != '\r' && (*p)[n] != '\n') {
        if (k + 1 < cap) dst[k++] = (*p)[n];
        n++;
    }
    dst[k] = '\0';
    *p += n;
    return n;
}

phev_v2_mesh_result_t phev_v2_mesh_parse_line(const char *line, const char *expected_pin, phev_v2_mesh_cmd_t *out)
{
    if (!out) return PHEV_MESH_IGNORED;
    memset(out, 0, sizeof *out);
    strcpy(out->name, "?");
    if (!line) return PHEV_MESH_IGNORED;
    const char *p = strstr(line, "PHEV C ");
    if (!p) return PHEV_MESH_IGNORED;
    p += 7;
    char tok[40], pin[40] = "";
    bool have_pin = false;
    size_t n = next_tok(&p, tok, sizeof tok);
    if (n && strncmp(tok, "pin=", 4) == 0) {
        have_pin = true;
        if (n >= sizeof tok) pin[0] = '\x01'; /* overlong pin never matches */
        else strcpy(pin, tok + 4);
        n = next_tok(&p, tok, sizeof tok);
    }
    if (n) {
        size_t m = strlen(tok);
        if (m >= sizeof out->name) m = sizeof out->name - 1;
        memcpy(out->name, tok, m);
        out->name[m] = '\0';
    }
    if (expected_pin && expected_pin[0] && (!have_pin || strcmp(pin, expected_pin) != 0)) return PHEV_MESH_BAD_PIN;
    char extra[8];
    if (!n || n >= sizeof tok || next_tok(&p, extra, sizeof extra)) return PHEV_MESH_BAD_CMD;
    for (size_t i = 0; i < sizeof k_cmds / sizeof k_cmds[0]; i++) {
        if (strcmp(tok, k_cmds[i].tok) == 0) {
            out->kind = k_cmds[i].kind;
            build_car(out);
            return PHEV_MESH_OK;
        }
    }
    return PHEV_MESH_BAD_CMD;
}
