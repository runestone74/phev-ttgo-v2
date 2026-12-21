/* Host unit tests for phev_v2_core. Build: make test */
#include <stdio.h>
#include <string.h>

#include "phev_v2_config.h"
#include "phev_v2_mesh.h"
#include "phev_v2_power.h"
#include "phev_v2_protocol.h"

static int g_pass, g_fail;
#define CHECK(c)                                                         \
    do {                                                                 \
        if (c) g_pass++;                                                 \
        else {                                                           \
            g_fail++;                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);          \
        }                                                                \
    } while (0)
#define HAS(s, sub) (strstr((s), (sub)) != NULL)

static int parse(const char *j, phev_v2_cmd_list_t *l) { return phev_v2_parse_commands(j, strlen(j), l); }

static void test_status(void)
{
    phev_v2_status_t s;
    char buf[1536];
    phev_v2_status_init(&s);
    CHECK(s.battery_percent == -1 && s.battery12v_mv == -1);
    int n = phev_v2_status_encode(&s, buf, sizeof buf);
    CHECK(n > 0 && (size_t)n == strlen(buf));
    CHECK(HAS(buf, "\"percent\":null"));
    CHECK(HAS(buf, "\"battery12vMv\":null"));
    CHECK(HAS(buf, "\"rssiDbm\":null"));
    CHECK(HAS(buf, "\"mode\":\"off\""));

    strcpy(s.date_sync, "2026-12-21T16:00:00Z");
    s.battery_percent = 78;
    s.charging = true;
    s.charge_time_remaining = 45;
    s.hvac_operating = true;
    s.hvac_mode = PHEV_HVAC_HEAT;
    s.hvac_time = 10;
    s.battery12v_mv = 12650;
    s.modem_rssi_dbm = -78;
    strcpy(s.modem_rat, "LTE");
    strcpy(s.modem_operator, "Op \"Q\"\\x\n");
    s.door_rear_left = true;
    s.locked = true;
    s.light_head = true;
    s.light_hazard = true;
    s.gps_lat = 59.329323;
    s.gps_lon = 18.068581;
    s.gps_accuracy_m = 4.5;
    s.gps_fix = true;
    n = phev_v2_status_encode(&s, buf, sizeof buf);
    CHECK(n > 0);
    CHECK(strncmp(buf, "{\"schemaVersion\":2,\"status\":{\"dateSync\":\"2026-12-21T16:00:00Z\"", 62) == 0);
    CHECK(HAS(buf, "\"battery\":{\"percent\":78,\"charging\":true,\"chargeTimeRemaining\":45}"));
    CHECK(HAS(buf, "\"hvac\":{\"operating\":true,\"mode\":\"heat\",\"time\":10}"));
    CHECK(HAS(buf, "\"battery12vMv\":12650"));
    CHECK(HAS(buf, "\"modem\":{\"rssiDbm\":-78,\"rat\":\"LTE\",\"operator\":\"Op \\\"Q\\\"\\\\x\\n\"}"));
    CHECK(HAS(buf, "\"doors\":{\"frontLeft\":false,\"frontRight\":false,\"rearLeft\":true,\"rearRight\":false,"
                   "\"hood\":false,\"trunk\":false,\"locked\":true}"));
    CHECK(HAS(buf, "\"lights\":{\"headlights\":true,\"parking\":false,\"hazard\":true,\"interior\":false}"));
    CHECK(HAS(buf, "\"gps\":{\"lat\":59.329323,\"lon\":18.068581,\"accuracyM\":4.5,\"fix\":true}}}"));
    CHECK(buf[n - 1] == '}');
    /* braces balance */
    int depth = 0, minimum = 0;
    bool in_str = false;
    for (int i = 0; i < n; i++) {
        if (buf[i] == '\\' && in_str) { i++; continue; }
        if (buf[i] == '"') in_str = !in_str;
        if (in_str) continue;
        if (buf[i] == '{') depth++;
        if (buf[i] == '}') depth--;
        if (depth < minimum) minimum = depth;
    }
    CHECK(depth == 0 && minimum == 0 && !in_str);

    /* every mode string */
    CHECK(strcmp(phev_v2_hvac_mode_str(PHEV_HVAC_COOL), "cool") == 0);
    CHECK(strcmp(phev_v2_hvac_mode_str(PHEV_HVAC_DEFROST), "defrost") == 0);
    CHECK(strcmp(phev_v2_hvac_mode_str((phev_v2_hvac_mode_t)99), "off") == 0);

    /* overflow protection at every size below full length */
    int full = n;
    int ok = 1;
    for (int sz = 1; sz <= full; sz++) {
        char small[1536];
        memset(small, 'X', sizeof small);
        int r = phev_v2_status_encode(&s, small, (size_t)sz);
        if (r != -1 || small[0] != '\0' || small[sz] != 'X') ok = 0;
    }
    CHECK(ok);
    CHECK(phev_v2_status_encode(&s, buf, (size_t)full + 1) == full);
    CHECK(phev_v2_status_encode(NULL, buf, sizeof buf) == -1);
    CHECK(phev_v2_status_encode(&s, NULL, 10) == -1);
    CHECK(phev_v2_status_encode(&s, buf, 0) == -1);

    char esc[16];
    CHECK(phev_v2_json_escape("a\x01" "b", esc, sizeof esc) == 8 && strcmp(esc, "a\\u0001b") == 0);
    CHECK(phev_v2_json_escape("abcdef", esc, 4) == -1 && esc[0] == '\0');
    CHECK(phev_v2_json_escape("\t", esc, sizeof esc) == 2 && strcmp(esc, "\\t") == 0);
}

static void test_commands(void)
{
    phev_v2_cmd_list_t l;
    CHECK(parse("{\"requests\":[{\"updateRegister\":{\"register\":2,\"value\":[33]}},{\"operation\":{\"airCon\":\"on\"}}]}", &l) == 0);
    CHECK(l.count == 2);
    CHECK(l.cmds[0].type == PHEV_CMD_HVAC_MODE && l.cmds[0].hvac_mode == PHEV_HVAC_COOL && l.cmds[0].hvac_time == -1);
    CHECK(l.cmds[0].reg == 2 && l.cmds[0].value_count == 1 && l.cmds[0].values[0] == 33);
    CHECK(l.cmds[1].type == PHEV_CMD_AIRCON_ON);

    CHECK(parse("{\"requests\":[{\"updateRegister\":{\"register\":2,\"value\":[34,2]}}]}", &l) == 0);
    CHECK(l.count == 1 && l.cmds[0].hvac_mode == PHEV_HVAC_HEAT && l.cmds[0].hvac_time == 2);
    CHECK(parse(" { \"requests\" : [ { \"updateRegister\" : { \"value\" : [ 35 ] , \"register\" : 2 } } ] } \n", &l) == 0);
    CHECK(l.count == 1 && l.cmds[0].hvac_mode == PHEV_HVAC_DEFROST);
    CHECK(parse("{\"requests\":[{\"updateRegister\":{\"register\":2,\"value\":34}}]}", &l) == 0);
    CHECK(l.count == 1 && l.cmds[0].hvac_mode == PHEV_HVAC_HEAT);
    CHECK(parse("{\"requests\":[{\"operation\":{\"airCon\":\"off\"}}]}", &l) == 0);
    CHECK(l.count == 1 && l.cmds[0].type == PHEV_CMD_AIRCON_OFF);
    CHECK(parse("{\"requests\":[{\"operation\":{\"headLights\":\"on\"}}]}", &l) == 0);
    CHECK(l.count == 1 && l.cmds[0].type == PHEV_CMD_HEADLIGHTS_ON);
    CHECK(parse("{\"requests\":[{\"operation\":{\"headLights\":\"off\"}}]}", &l) == 0);
    CHECK(l.count == 1 && l.cmds[0].type == PHEV_CMD_HEADLIGHTS_OFF);
    CHECK(parse("{\"requests\":[{\"operation\":{\"parkingLights\":\"on\"}}]}", &l) == 0);
    CHECK(l.count == 1 && l.cmds[0].type == PHEV_CMD_PARKING_ON);
    CHECK(parse("{\"requests\":[{\"operation\":{\"parkingLights\":\"off\",\"headLights\":\"on\"}}]}", &l) == 0);
    CHECK(l.count == 2 && l.cmds[0].type == PHEV_CMD_PARKING_OFF && l.cmds[1].type == PHEV_CMD_HEADLIGHTS_ON);
    /* other register passes through raw */
    CHECK(parse("{\"requests\":[{\"updateRegister\":{\"register\":10,\"value\":[1,2,3]}}]}", &l) == 0);
    CHECK(l.count == 1 && l.cmds[0].type == PHEV_CMD_UPDATE_REGISTER && l.cmds[0].reg == 10 && l.cmds[0].value_count == 3 &&
          l.cmds[0].values[2] == 3);
    /* register 2 with unknown value -> raw */
    CHECK(parse("{\"requests\":[{\"updateRegister\":{\"register\":2,\"value\":[1]}}]}", &l) == 0);
    CHECK(l.count == 1 && l.cmds[0].type == PHEV_CMD_UPDATE_REGISTER);
    /* unknown keys and values ignored */
    CHECK(parse("{\"id\":\"x\",\"meta\":{\"a\":[1,{\"b\":null}],\"t\":true},\"requests\":[{\"operation\":{\"airCon\":\"maybe\",\"foo\":1}},{}]}", &l) == 0);
    CHECK(l.count == 0);
    CHECK(parse("{\"requests\":[]}", &l) == 0 && l.count == 0);
    /* escapes in strings */
    CHECK(parse("{\"requests\":[{\"operation\":{\"air\\u0043on\":\"on\",\"x\":\"a\\\"b\"}}]}", &l) == 0);
    /* trailing NUL tolerated */
    CHECK(phev_v2_parse_commands("{\"requests\":[]}\0", 16, &l) == 0);

    /* malformed */
    CHECK(parse("", &l) == PHEV_PARSE_ERR_SYNTAX);
    CHECK(parse("not json", &l) == PHEV_PARSE_ERR_SYNTAX);
    CHECK(parse("{\"requests\":[", &l) == PHEV_PARSE_ERR_SYNTAX);
    CHECK(parse("{\"requests\":[{\"operation\":{\"airCon\":\"on\"}}]", &l) == PHEV_PARSE_ERR_SYNTAX);
    CHECK(parse("{\"requests\":[{\"operation\":{\"airCon\":on}}]}", &l) == PHEV_PARSE_ERR_SYNTAX);
    CHECK(parse("{\"requests\":[{\"updateRegister\":{\"register\":2}}]}", &l) == PHEV_PARSE_ERR_SYNTAX);
    CHECK(parse("{\"requests\":[{\"updateRegister\":{\"register\":2,\"value\":[300]}}]}", &l) == PHEV_PARSE_ERR_SYNTAX);
    CHECK(parse("{\"requests\":[{\"updateRegister\":{\"register\":-1,\"value\":[1]}}]}", &l) == PHEV_PARSE_ERR_SYNTAX);
    CHECK(parse("{\"requests\":[{\"updateRegister\":{\"register\":2,\"value\":[1,2,3,4,5,6,7,8,9]}}]}", &l) == PHEV_PARSE_ERR_TOO_MANY);
    CHECK(parse("{\"requests\":{}}", &l) == PHEV_PARSE_ERR_SYNTAX);
    CHECK(parse("{\"other\":1}", &l) == PHEV_PARSE_ERR_NO_REQUESTS);
    CHECK(parse("{}", &l) == PHEV_PARSE_ERR_NO_REQUESTS);
    CHECK(parse("{\"requests\":[]} junk", &l) == PHEV_PARSE_ERR_SYNTAX);
    CHECK(parse("{\"requests\":[],}", &l) == PHEV_PARSE_ERR_SYNTAX);
    CHECK(parse("{\"a\":\"unterminated}", &l) == PHEV_PARSE_ERR_SYNTAX);
    CHECK(parse("{\"a\":\"bad\\q\"}", &l) == PHEV_PARSE_ERR_SYNTAX);
    CHECK(phev_v2_parse_commands(NULL, 0, &l) == PHEV_PARSE_ERR_ARGS);
    CHECK(phev_v2_parse_commands("{}", 2, NULL) == PHEV_PARSE_ERR_ARGS);
    /* deep nesting rejected, no stack blowup */
    char deep[256] = "{\"x\":";
    for (int i = 0; i < 40; i++) strcat(deep, "[");
    for (int i = 0; i < 40; i++) strcat(deep, "]");
    strcat(deep, "}");
    CHECK(parse(deep, &l) == PHEV_PARSE_ERR_SYNTAX);
    /* too many commands */
    char many[1024] = "{\"requests\":[";
    for (int i = 0; i < 9; i++) strcat(many, i ? ",{\"operation\":{\"airCon\":\"on\"}}" : "{\"operation\":{\"airCon\":\"on\"}}");
    strcat(many, "]}");
    CHECK(parse(many, &l) == PHEV_PARSE_ERR_TOO_MANY);
    /* not NUL terminated: length respected */
    const char *trunc = "{\"requests\":[]}XXXX";
    CHECK(phev_v2_parse_commands(trunc, 15, &l) == 0);
    CHECK(phev_v2_parse_commands(trunc, 10, &l) == PHEV_PARSE_ERR_SYNTAX);

    /* control */
    CHECK(phev_v2_parse_control("", 0) == PHEV_CTRL_REBOOT);
    CHECK(phev_v2_parse_control(NULL, 0) == PHEV_CTRL_REBOOT);
    CHECK(phev_v2_parse_control("  \n", 3) == PHEV_CTRL_REBOOT);
    CHECK(phev_v2_parse_control("\"\"", 2) == PHEV_CTRL_REBOOT);
    CHECK(phev_v2_parse_control("forceota", 8) == PHEV_CTRL_FORCE_OTA);
    CHECK(phev_v2_parse_control("\"forceota\"", 10) == PHEV_CTRL_FORCE_OTA);
    CHECK(phev_v2_parse_control("sleep\n", 6) == PHEV_CTRL_SLEEP);
    CHECK(phev_v2_parse_control("sleepy", 6) == PHEV_CTRL_UNKNOWN);
    CHECK(phev_v2_parse_control("reboot", 6) == PHEV_CTRL_UNKNOWN);
    CHECK(phev_v2_parse_control("forceotaX", 8) == PHEV_CTRL_FORCE_OTA);
}

static void test_reg29_topics_modem(void)
{
    CHECK(phev_v2_reg29_to_percent(5) == -1);
    CHECK(phev_v2_reg29_to_percent(95) == -1);
    CHECK(phev_v2_reg29_to_percent(0) == -1);
    CHECK(phev_v2_reg29_to_percent(6) == 0);
    CHECK(phev_v2_reg29_to_percent(50) == 50);
    CHECK(phev_v2_reg29_to_percent(75) == 78);
    CHECK(phev_v2_reg29_to_percent(94) == 100);

    char t[64];
    CHECK(phev_v2_topic(t, sizeof t, "/ttgo/devices", "demo", "status") == 25 &&
          strcmp(t, "/ttgo/devices/demo/status") == 0);
    CHECK(phev_v2_topic(t, 10, "/ttgo/devices", "demo", "status") == -1 && t[0] == '\0');
    CHECK(phev_v2_topic(t, sizeof t, NULL, "demo", "x") == -1);

    int rssi = 0;
    CHECK(phev_v2_parse_csq("\r\n+CSQ: 18,99\r\nOK\r\n", &rssi) && rssi == -77);
    CHECK(phev_v2_parse_csq("+CSQ: 0,0", &rssi) && rssi == -113);
    CHECK(!phev_v2_parse_csq("+CSQ: 99,99", &rssi));
    CHECK(!phev_v2_parse_csq("ERROR", &rssi));
    char rat[12], op[32];
    CHECK(phev_v2_parse_cpsi("+CPSI: LTE,Online,240-01,0x1234,1234567,123,EUTRAN-BAND3,1300,5,5,-90,-1000,-700,12", rat, sizeof rat) &&
          strcmp(rat, "LTE") == 0);
    CHECK(!phev_v2_parse_cpsi("+CPSI: NO SERVICE,Online", rat, sizeof rat));
    CHECK(phev_v2_parse_cpsi("+CPSI: GSM,Online,240-01", rat, sizeof rat) && strcmp(rat, "GSM") == 0);
    CHECK(phev_v2_parse_cops("+COPS: 0,0,\"Example Net\",7", op, sizeof op) && strcmp(op, "Example Net") == 0);
    CHECK(!phev_v2_parse_cops("+COPS: 0", op, sizeof op));
    double lat = 0, lon = 0, acc = 0;
    CHECK(phev_v2_parse_cgnssinfo("+CGNSSINFO: 2,09,05,00,5919.759380,N,01804.114860,E,211226,160000.0,32.9,0.0,255.0,1.1,0.8,0.7",
                                  &lat, &lon, &acc));
    CHECK(lat > 59.3293 && lat < 59.3294 && lon > 18.0685 && lon < 18.0686 && acc > 3.9 && acc < 4.1);
    CHECK(phev_v2_parse_cgnssinfo("+CGNSSINFO: 3,10,04,00,03,3345.123456,S,07030.654321,W,211226,160000.0,10.0,0.0,0.0,1.5,1.0,1.1",
                                  &lat, &lon, &acc));
    CHECK(lat < -33.75 && lat > -33.76 && lon < -70.51 && lon > -70.52);
    CHECK(!phev_v2_parse_cgnssinfo("+CGNSSINFO: ,,,,,,,,,,,,,,,", &lat, &lon, &acc));
    CHECK(!phev_v2_parse_cgnssinfo("OK", &lat, &lon, &acc));
}

static void test_power(void)
{
    phev_v2_power_cfg_t c;
    phev_v2_power_cfg_default(&c);
    CHECK(c.low_12v_sleep_mv == 11800 && c.critical_12v_mv == 11400 && c.hysteresis_mv == 300);
    CHECK(phev_v2_power_cfg_valid(&c));
    phev_v2_power_t p;
    phev_v2_power_init(&p, &c);
    CHECK(p.state == PHEV_PWR_NORMAL);
    CHECK(phev_v2_power_update(&p, 12600) == PHEV_PWR_NORMAL);
    CHECK(phev_v2_power_update(&p, 11801) == PHEV_PWR_NORMAL);
    CHECK(phev_v2_power_update(&p, 11800) == PHEV_PWR_LOW);
    CHECK(phev_v2_power_update(&p, 11900) == PHEV_PWR_LOW);   /* hysteresis */
    CHECK(phev_v2_power_update(&p, 12099) == PHEV_PWR_LOW);
    CHECK(phev_v2_power_update(&p, 12100) == PHEV_PWR_NORMAL);
    CHECK(phev_v2_power_update(&p, 11400) == PHEV_PWR_CRITICAL);
    CHECK(phev_v2_power_update(&p, 11650) == PHEV_PWR_CRITICAL);
    CHECK(phev_v2_power_update(&p, 11700) == PHEV_PWR_LOW);
    CHECK(phev_v2_power_update(&p, 11300) == PHEV_PWR_CRITICAL);
    CHECK(phev_v2_power_update(&p, 12200) == PHEV_PWR_NORMAL);
    /* direct drop to critical */
    CHECK(phev_v2_power_update(&p, 11000) == PHEV_PWR_CRITICAL);
    /* sensor faults keep state */
    CHECK(phev_v2_power_update(&p, 0) == PHEV_PWR_CRITICAL && p.fault_count == 1);
    CHECK(phev_v2_power_update(&p, 30000) == PHEV_PWR_CRITICAL && p.fault_count == 2);
    CHECK(p.last_mv == 11000);
    CHECK(phev_v2_power_update(&p, 14400) == PHEV_PWR_NORMAL && p.fault_count == 0); /* charging */

    /* sleep policy */
    CHECK(phev_v2_power_sleep_seconds(&p, 0, true, false) == 0);
    CHECK(phev_v2_power_sleep_seconds(&p, 599, true, false) == 0);
    CHECK(phev_v2_power_sleep_seconds(&p, 600, true, false) == 900);
    CHECK(phev_v2_power_sleep_seconds(&p, 600, false, false) == 1800);
    CHECK(phev_v2_power_sleep_seconds(&p, 6000, true, true) == 0);
    phev_v2_power_update(&p, 11700);
    CHECK(p.state == PHEV_PWR_LOW && phev_v2_power_sleep_seconds(&p, 0, true, true) == 3600);
    phev_v2_power_update(&p, 11200);
    CHECK(phev_v2_power_sleep_seconds(&p, 0, true, false) == 21600);
    CHECK(phev_v2_power_sleep_seconds(NULL, 0, true, false) == 0);

    CHECK(phev_v2_power_adc_to_battery_mv(2219, 5700) == 12648);
    CHECK(phev_v2_power_adc_to_battery_mv(0, 5700) == 0);
    CHECK(strcmp(phev_v2_power_state_str(PHEV_PWR_LOW), "low") == 0);
    CHECK(strcmp(phev_v2_power_state_str(PHEV_PWR_CRITICAL), "critical") == 0);
    CHECK(strcmp(phev_v2_power_state_str(PHEV_PWR_NORMAL), "normal") == 0);

    /* invalid configs fall back to defaults */
    phev_v2_power_cfg_t bad = c;
    bad.critical_12v_mv = 12000;
    CHECK(!phev_v2_power_cfg_valid(&bad));
    phev_v2_power_init(&p, &bad);
    CHECK(p.cfg.critical_12v_mv == 11400);
    bad = c; bad.hysteresis_mv = 10; CHECK(!phev_v2_power_cfg_valid(&bad));
    bad = c; bad.low_12v_sleep_mv = 14000; CHECK(!phev_v2_power_cfg_valid(&bad));
    bad = c; bad.wake_interval_s = 0; CHECK(!phev_v2_power_cfg_valid(&bad));
    CHECK(!phev_v2_power_cfg_valid(NULL));
    /* custom thresholds */
    phev_v2_power_cfg_t cu = c;
    cu.low_12v_sleep_mv = 12000; cu.critical_12v_mv = 11500; cu.hysteresis_mv = 200;
    phev_v2_power_init(&p, &cu);
    CHECK(phev_v2_power_update(&p, 11990) == PHEV_PWR_LOW);
    CHECK(phev_v2_power_update(&p, 12150) == PHEV_PWR_LOW);
    CHECK(phev_v2_power_update(&p, 12200) == PHEV_PWR_NORMAL);
}

static void fill_valid(phev_v2_config_t *c)
{
    phev_v2_config_default(c);
    strcpy(c->car_ssid, "REMOTE123abc");
    strcpy(c->car_pass, "carpassword");
}

static void test_config_discovery(void)
{
    phev_v2_config_t c;
    phev_v2_config_default(&c);
    CHECK(strcmp(c.device_id, "demo") == 0 && strcmp(c.topic_prefix, "/ttgo/devices") == 0);
    CHECK(strcmp(c.apn, "YOUR_APN") == 0 && c.low_12v_sleep_mv == 11800 && c.critical_12v_mv == 11400);
    CHECK(phev_v2_config_validate(&c) == PHEV_CFG_ERR_CAR_SSID);
    fill_valid(&c);
    CHECK(phev_v2_config_validate(&c) == PHEV_CFG_OK);
    CHECK(strcmp(phev_v2_config_error_str(0), "ok") == 0);
    strcpy(c.device_id, "bad id"); CHECK(phev_v2_config_validate(&c) & PHEV_CFG_ERR_DEVICE_ID);
    c.device_id[0] = 0; CHECK(phev_v2_config_validate(&c) & PHEV_CFG_ERR_DEVICE_ID);
    fill_valid(&c); c.apn[0] = 0; CHECK(phev_v2_config_validate(&c) == PHEV_CFG_ERR_APN);
    c.net_mode = PHEV_NET_WIFI_ONLY; CHECK(phev_v2_config_validate(&c) == PHEV_CFG_ERR_HOME_SSID);
    strcpy(c.home_ssid, "HomeNet"); CHECK(phev_v2_config_validate(&c) == PHEV_CFG_OK);
    strcpy(c.home_pass, "short"); CHECK(phev_v2_config_validate(&c) == PHEV_CFG_ERR_PASS);
    fill_valid(&c); strcpy(c.mqtt_uri, "http://x"); CHECK(phev_v2_config_validate(&c) == PHEV_CFG_ERR_MQTT_URI);
    strcpy(c.mqtt_uri, "mqtts://"); CHECK(phev_v2_config_validate(&c) == PHEV_CFG_ERR_MQTT_URI);
    strcpy(c.mqtt_uri, "mqtt://192.168.1.10:1883"); CHECK(phev_v2_config_validate(&c) == PHEV_CFG_OK);
    strcpy(c.mqtt_uri, "wss://broker.example.com/mqtt"); CHECK(phev_v2_config_validate(&c) == PHEV_CFG_OK);
    strcpy(c.topic_prefix, "/ttgo/devices/"); CHECK(phev_v2_config_validate(&c) == PHEV_CFG_ERR_PREFIX);
    strcpy(c.topic_prefix, "/ttgo/#"); CHECK(phev_v2_config_validate(&c) == PHEV_CFG_ERR_PREFIX);
    strcpy(c.topic_prefix, "phev"); CHECK(phev_v2_config_validate(&c) == PHEV_CFG_OK);
    c.critical_12v_mv = 11900; CHECK(phev_v2_config_validate(&c) == PHEV_CFG_ERR_12V);
    fill_valid(&c); strcpy(c.ota_url, "http://x/fw.bin"); CHECK(phev_v2_config_validate(&c) == PHEV_CFG_ERR_OTA_URL);
    strcpy(c.ota_url, "https://ota.example.com/phev.bin"); CHECK(phev_v2_config_validate(&c) == PHEV_CFG_OK);
    c.idle_sleep_s = 10; CHECK(phev_v2_config_validate(&c) == PHEV_CFG_ERR_IDLE);
    CHECK(phev_v2_config_validate(NULL) == PHEV_CFG_ERR_NULL);
    CHECK(strstr(phev_v2_config_error_str(PHEV_CFG_ERR_APN), "APN") != NULL);
    char small[5];
    CHECK(!phev_v2_strlcpy(small, "toolong", sizeof small) && strcmp(small, "tool") == 0);
    CHECK(phev_v2_strlcpy(small, "ok", sizeof small) && strcmp(small, "ok") == 0);

    char t[128], pl[1024];
    CHECK(phev_v2_discovery_topic(t, sizeof t, "homeassistant", "demo", PHEV_DISC_BATTERY) > 0 &&
          strcmp(t, "homeassistant/sensor/phev_demo_battery/config") == 0);
    CHECK(phev_v2_discovery_topic(t, sizeof t, NULL, "demo", PHEV_DISC_CHARGING) > 0 &&
          strcmp(t, "homeassistant/binary_sensor/phev_demo_charging/config") == 0);
    CHECK(phev_v2_discovery_topic(t, sizeof t, "homeassistant", "demo", PHEV_DISC_COUNT) == -1);
    const char *expect_obj[] = {"battery", "battery_12v", "hvac_mode", "charging", "connectivity"};
    for (int k = 0; k < PHEV_DISC_COUNT; k++) {
        int n = phev_v2_discovery_payload(pl, sizeof pl, "/ttgo/devices", "demo", "2.0.0", (phev_v2_disc_kind_t)k);
        char uid[64];
        snprintf(uid, sizeof uid, "\"unique_id\":\"phev_demo_%s\"", expect_obj[k]);
        CHECK(n > 0 && HAS(pl, uid) && HAS(pl, "\"sw_version\":\"2.0.0\"") && HAS(pl, "\"identifiers\":[\"phev_demo\"]"));
        CHECK(pl[0] == '{' && pl[n - 1] == '}');
        int ok = 1;
        for (int sz = 1; sz <= n; sz++) {
            if (phev_v2_discovery_payload(pl, (size_t)sz, "/ttgo/devices", "demo", "2.0.0", (phev_v2_disc_kind_t)k) != -1) ok = 0;
        }
        CHECK(ok);
    }
    phev_v2_discovery_payload(pl, sizeof pl, "/ttgo/devices", "demo", "2.0.0", PHEV_DISC_BATTERY);
    CHECK(HAS(pl, "\"state_topic\":\"/ttgo/devices/demo/status\"") && HAS(pl, "value_json.status.battery.percent") &&
          HAS(pl, "\"device_class\":\"battery\"") && HAS(pl, "\"unit_of_measurement\":\"%\"") &&
          HAS(pl, "\"availability_topic\":\"/ttgo/devices/demo/availability\""));
    phev_v2_discovery_payload(pl, sizeof pl, "/ttgo/devices", "demo", "2.0.0", PHEV_DISC_BATTERY_12V);
    CHECK(HAS(pl, "battery12vMv") && HAS(pl, "\"device_class\":\"voltage\"") && HAS(pl, "\"unit_of_measurement\":\"V\""));
    phev_v2_discovery_payload(pl, sizeof pl, "/ttgo/devices", "demo", "2.0.0", PHEV_DISC_HVAC_MODE);
    CHECK(HAS(pl, "value_json.status.hvac.mode"));
    phev_v2_discovery_payload(pl, sizeof pl, "/ttgo/devices", "demo", "2.0.0", PHEV_DISC_CHARGING);
    CHECK(HAS(pl, "battery_charging") && HAS(pl, "value_json.status.battery.charging"));
    phev_v2_discovery_payload(pl, sizeof pl, "/ttgo/devices", "demo", "2.0.0", PHEV_DISC_CONNECTIVITY);
    CHECK(HAS(pl, "\"state_topic\":\"/ttgo/devices/demo/availability\"") && HAS(pl, "\"payload_on\":\"online\"") &&
          HAS(pl, "\"payload_off\":\"offline\"") && !HAS(pl, "availability_topic"));
    CHECK(phev_v2_discovery_payload(pl, sizeof pl, NULL, "demo", "2.0.0", PHEV_DISC_BATTERY) == -1);
}


static void test_mesh(void)
{
    phev_v2_status_t s;
    phev_v2_status_init(&s);
    char b[128];
    s.battery_percent = 78; s.charging = false; s.charge_time_remaining = 0; s.hvac_operating = false;
    s.hvac_mode = PHEV_HVAC_OFF; s.hvac_time = 0; s.battery12v_mv = 12650; s.locked = true;
    int n = phev_v2_mesh_encode_status(&s, b, sizeof b);
    CHECK(strcmp(b, "PHEV S bat=78 chg=0 rem=0 hvac=0 mode=off t=0 v12=12650 lk=1\n") == 0);
    CHECK(n == (int)strlen(b));
    s.battery_percent = -1; s.battery12v_mv = -1; s.charging = true; s.charge_time_remaining = 95;
    s.hvac_operating = true; s.hvac_mode = PHEV_HVAC_HEAT; s.hvac_time = 20; s.locked = false;
    phev_v2_mesh_encode_status(&s, b, sizeof b);
    CHECK(strcmp(b, "PHEV S bat=? chg=1 rem=95 hvac=1 mode=heat t=20 v12=? lk=0\n") == 0);
    s.hvac_mode = PHEV_HVAC_COOL; phev_v2_mesh_encode_status(&s, b, sizeof b); CHECK(HAS(b, "mode=cool "));
    s.hvac_mode = PHEV_HVAC_DEFROST; phev_v2_mesh_encode_status(&s, b, sizeof b); CHECK(HAS(b, "mode=defrost "));
    /* worst case clamped stays < 80 bytes */
    s.battery_percent = 5000; s.charge_time_remaining = 999999; s.hvac_time = -50; s.battery12v_mv = 9999999;
    n = phev_v2_mesh_encode_status(&s, b, sizeof b);
    CHECK(n > 0 && n < 80 && HAS(b, "bat=100 ") && HAS(b, "rem=9999 ") && HAS(b, "t=0 ") && HAS(b, "v12=99999 "));
    /* buffer bounds */
    int full = n, ok = 1;
    for (int cap = 1; cap <= full; cap++) {
        char sm[128];
        memset(sm, 'x', sizeof sm);
        if (phev_v2_mesh_encode_status(&s, sm, (size_t)cap) != -1 || sm[0] != '\0') ok = 0;
    }
    CHECK(ok);
    CHECK(phev_v2_mesh_encode_status(&s, b, (size_t)full + 1) == full);
    CHECK(phev_v2_mesh_encode_status(NULL, b, sizeof b) == -1 && b[0] == '\0');
    CHECK(phev_v2_mesh_encode_status(&s, NULL, 10) == -1);

    /* ACK */
    phev_v2_mesh_encode_ack("heat", NULL, b, sizeof b); CHECK(strcmp(b, "PHEV A heat ok\n") == 0);
    phev_v2_mesh_encode_ack("heat", "", b, sizeof b); CHECK(strcmp(b, "PHEV A heat ok\n") == 0);
    phev_v2_mesh_encode_ack("heat", "pin", b, sizeof b); CHECK(strcmp(b, "PHEV A heat err=pin\n") == 0);
    phev_v2_mesh_encode_ack("lights=on", "car", b, sizeof b); CHECK(strcmp(b, "PHEV A lights=on err=car\n") == 0);
    phev_v2_mesh_encode_ack("xyz", "badcmd", b, sizeof b); CHECK(strcmp(b, "PHEV A xyz err=badcmd\n") == 0);
    phev_v2_mesh_encode_ack(NULL, "badcmd", b, sizeof b); CHECK(strcmp(b, "PHEV A ? err=badcmd\n") == 0);
    phev_v2_mesh_encode_ack("a b\n", NULL, b, sizeof b); CHECK(strcmp(b, "PHEV A ab ok\n") == 0);
    CHECK(phev_v2_mesh_encode_ack("heat", NULL, b, 10) == -1 && b[0] == '\0');
    CHECK(phev_v2_mesh_encode_ack("heat", NULL, b, 16) == 15);

    /* every command */
    static const struct { const char *l; phev_v2_mesh_kind_t k; size_t ncar; phev_v2_cmd_type_t t0; } cs[] = {
        {"PHEV C heat", PHEV_MESH_CMD_HEAT, 2, PHEV_CMD_HVAC_MODE},
        {"PHEV C cool", PHEV_MESH_CMD_COOL, 2, PHEV_CMD_HVAC_MODE},
        {"PHEV C defrost", PHEV_MESH_CMD_DEFROST, 2, PHEV_CMD_HVAC_MODE},
        {"PHEV C off", PHEV_MESH_CMD_OFF, 1, PHEV_CMD_AIRCON_OFF},
        {"PHEV C lights=on", PHEV_MESH_CMD_LIGHTS_ON, 1, PHEV_CMD_HEADLIGHTS_ON},
        {"PHEV C lights=off", PHEV_MESH_CMD_LIGHTS_OFF, 1, PHEV_CMD_HEADLIGHTS_OFF},
        {"PHEV C parking=on", PHEV_MESH_CMD_PARKING_ON, 1, PHEV_CMD_PARKING_ON},
        {"PHEV C parking=off", PHEV_MESH_CMD_PARKING_OFF, 1, PHEV_CMD_PARKING_OFF},
        {"PHEV C status", PHEV_MESH_CMD_STATUS, 0, PHEV_CMD_NONE},
        {"PHEV C reboot", PHEV_MESH_CMD_REBOOT, 0, PHEV_CMD_NONE},
        {"PHEV C sleep", PHEV_MESH_CMD_SLEEP, 0, PHEV_CMD_NONE},
    };
    phev_v2_mesh_cmd_t m;
    for (size_t i = 0; i < sizeof cs / sizeof cs[0]; i++) {
        CHECK(phev_v2_mesh_parse_line(cs[i].l, NULL, &m) == PHEV_MESH_OK);
        CHECK(m.kind == cs[i].k && strcmp(m.name, cs[i].l + 7) == 0 && m.car.count == cs[i].ncar);
        CHECK(cs[i].ncar == 0 || m.car.cmds[0].type == cs[i].t0);
        CHECK(phev_v2_mesh_needs_car(m.kind) == (cs[i].ncar > 0));
    }
    phev_v2_mesh_parse_line("PHEV C heat", "", &m);
    CHECK(m.car.cmds[0].hvac_mode == PHEV_HVAC_HEAT && m.car.cmds[1].type == PHEV_CMD_AIRCON_ON);
    phev_v2_mesh_parse_line("PHEV C defrost", NULL, &m); CHECK(m.car.cmds[0].hvac_mode == PHEV_HVAC_DEFROST);

    /* prefixes from the Meshtastic Serial Module, trailing CR/LF/space */
    CHECK(phev_v2_mesh_parse_line("USER: PHEV C heat", NULL, &m) == PHEV_MESH_OK && m.kind == PHEV_MESH_CMD_HEAT);
    CHECK(phev_v2_mesh_parse_line("a1b2: PHEV C status\r\n", NULL, &m) == PHEV_MESH_OK && m.kind == PHEV_MESH_CMD_STATUS);
    CHECK(phev_v2_mesh_parse_line("N0CALL-9: PHEV C pin=1234 cool  ", "1234", &m) == PHEV_MESH_OK && m.kind == PHEV_MESH_CMD_COOL);
    CHECK(phev_v2_mesh_parse_line("PHEV C   off", NULL, &m) == PHEV_MESH_OK);

    /* PIN */
    CHECK(phev_v2_mesh_parse_line("PHEV C pin=1234 heat", "1234", &m) == PHEV_MESH_OK);
    CHECK(phev_v2_mesh_parse_line("PHEV C pin=1234 heat", NULL, &m) == PHEV_MESH_OK);
    CHECK(phev_v2_mesh_parse_line("PHEV C heat", "1234", &m) == PHEV_MESH_BAD_PIN && strcmp(m.name, "heat") == 0);
    CHECK(phev_v2_mesh_parse_line("PHEV C pin=9999 heat", "1234", &m) == PHEV_MESH_BAD_PIN && m.car.count == 0);
    CHECK(phev_v2_mesh_parse_line("PHEV C pin=12345 heat", "1234", &m) == PHEV_MESH_BAD_PIN);
    CHECK(phev_v2_mesh_parse_line("PHEV C pin= heat", "1234", &m) == PHEV_MESH_BAD_PIN);
    CHECK(phev_v2_mesh_parse_line("PHEV C pin=1234567890123456789012345678901234567890 heat", "1234", &m) == PHEV_MESH_BAD_PIN);
    CHECK(strcmp(phev_v2_mesh_result_err(PHEV_MESH_BAD_PIN), "pin") == 0 &&
          strcmp(phev_v2_mesh_result_err(PHEV_MESH_BAD_CMD), "badcmd") == 0 && phev_v2_mesh_result_err(PHEV_MESH_OK) == NULL);

    /* malformed / ignored */
    CHECK(phev_v2_mesh_parse_line("hello mesh", NULL, &m) == PHEV_MESH_IGNORED);
    CHECK(phev_v2_mesh_parse_line("PHEV S bat=78 chg=0", NULL, &m) == PHEV_MESH_IGNORED);
    CHECK(phev_v2_mesh_parse_line("PHEV A heat ok", NULL, &m) == PHEV_MESH_IGNORED);
    CHECK(phev_v2_mesh_parse_line("PHEV Cheat", NULL, &m) == PHEV_MESH_IGNORED);
    CHECK(phev_v2_mesh_parse_line("", NULL, &m) == PHEV_MESH_IGNORED);
    CHECK(phev_v2_mesh_parse_line(NULL, NULL, &m) == PHEV_MESH_IGNORED);
    CHECK(phev_v2_mesh_parse_line("PHEV C heat", NULL, NULL) == PHEV_MESH_IGNORED);
    CHECK(phev_v2_mesh_parse_line("PHEV C ", NULL, &m) == PHEV_MESH_BAD_CMD && strcmp(m.name, "?") == 0);
    CHECK(phev_v2_mesh_parse_line("PHEV C fly", NULL, &m) == PHEV_MESH_BAD_CMD && strcmp(m.name, "fly") == 0);
    CHECK(phev_v2_mesh_parse_line("PHEV C HEAT", NULL, &m) == PHEV_MESH_BAD_CMD);
    CHECK(phev_v2_mesh_parse_line("PHEV C heat now", NULL, &m) == PHEV_MESH_BAD_CMD);
    CHECK(phev_v2_mesh_parse_line("PHEV C lights=maybe", NULL, &m) == PHEV_MESH_BAD_CMD);
    CHECK(phev_v2_mesh_parse_line("PHEV C pin=1234", "1234", &m) == PHEV_MESH_BAD_CMD);
    CHECK(phev_v2_mesh_parse_line("PHEV C averyveryverylongcommandname", NULL, &m) == PHEV_MESH_BAD_CMD &&
          strlen(m.name) == PHEV_MESH_CMD_NAME_LEN - 1);
    phev_v2_mesh_encode_ack(m.name, "badcmd", b, sizeof b); CHECK(strlen(b) < 80);

    /* config: mesh fields */
    phev_v2_config_t c;
    phev_v2_config_default(&c);
    CHECK(c.mesh_status_interval_s == 300 && c.mesh_pin[0] == '\0');
    c.net_mode = PHEV_NET_MESHTASTIC;
    phev_v2_strlcpy(c.car_ssid, "REMOTE123456", sizeof c.car_ssid);
    c.mqtt_uri[0] = '\0';
    CHECK(phev_v2_config_validate(&c) == PHEV_CFG_OK);
    phev_v2_strlcpy(c.mesh_pin, "1234abcd", sizeof c.mesh_pin); CHECK(phev_v2_config_validate(&c) == PHEV_CFG_OK);
    phev_v2_strlcpy(c.mesh_pin, "12 34", sizeof c.mesh_pin); CHECK(phev_v2_config_validate(&c) & PHEV_CFG_ERR_MESH);
    c.mesh_pin[0] = '\0'; c.mesh_status_interval_s = 10; CHECK(phev_v2_config_validate(&c) & PHEV_CFG_ERR_MESH);
    CHECK(HAS(phev_v2_config_error_str(PHEV_CFG_ERR_MESH), "mesh"));
    c.mesh_status_interval_s = 300; c.net_mode = PHEV_NET_LTE; CHECK(phev_v2_config_validate(&c) & PHEV_CFG_ERR_MQTT_URI);
}

int main(void)
{
    test_status();
    test_commands();
    test_reg29_topics_modem();
    test_power();
    test_config_discovery();
    test_mesh();
    printf("%d/%d checks passed\n", g_pass, g_pass + g_fail);
    return g_fail ? 1 : 0;
}
