#include "prov_portal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "app_state.h"
#include "config_store.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "net_wifi.h"
#include "sdkconfig.h"

static const char *TAG = "portal";
#define AP_SSID "PHEV-REMOTE-SETUP"

/* ---- DNS catch-all: answer every A query with 192.168.4.1 ---- */
static void dns_task(void *arg)
{
    (void)arg;
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (sock < 0 || bind(sock, (struct sockaddr *)&addr, sizeof addr) < 0) {
        ESP_LOGE(TAG, "DNS bind failed");
        vTaskDelete(NULL);
        return;
    }
    uint8_t buf[512];
    for (;;) {
        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        int n = recvfrom(sock, buf, sizeof buf - 16, 0, (struct sockaddr *)&from, &fl);
        if (n < 12) continue;
        int qd = (buf[4] << 8) | buf[5];
        if (qd < 1) continue;
        int p = 12;
        while (p < n && buf[p]) p += buf[p] + 1;
        p += 5; /* zero byte + qtype + qclass */
        if (p > n) continue;
        buf[2] = 0x81; buf[3] = 0x80;           /* response, no error */
        buf[4] = 0; buf[5] = 1;                 /* 1 question */
        buf[6] = 0; buf[7] = 1;                 /* 1 answer */
        buf[8] = buf[9] = buf[10] = buf[11] = 0;
        const uint8_t ans[] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 192, 168, 4, 1};
        memcpy(buf + p, ans, sizeof ans);
        sendto(sock, buf, (size_t)(p + (int)sizeof ans), 0, (struct sockaddr *)&from, fl);
    }
}

/* ---- helpers ---- */
static void url_decode(char *s)
{
    char *o = s;
    for (char *p = s; *p; p++) {
        if (*p == '+') *o++ = ' ';
        else if (*p == '%' && p[1] && p[2]) {
            char hex[3] = {p[1], p[2], 0};
            *o++ = (char)strtol(hex, NULL, 16);
            p += 2;
        } else *o++ = *p;
    }
    *o = '\0';
}

static void html_attr(httpd_req_t *req, const char *s)
{
    char out[8];
    for (; *s; s++) {
        switch (*s) {
        case '&': httpd_resp_sendstr_chunk(req, "&amp;"); break;
        case '<': httpd_resp_sendstr_chunk(req, "&lt;"); break;
        case '>': httpd_resp_sendstr_chunk(req, "&gt;"); break;
        case '"': httpd_resp_sendstr_chunk(req, "&quot;"); break;
        default:
            out[0] = *s; out[1] = 0;
            httpd_resp_sendstr_chunk(req, out);
        }
    }
}

static void field(httpd_req_t *req, const char *label, const char *name, const char *val, const char *type)
{
    char head[192];
    snprintf(head, sizeof head, "<label>%s<input type=\"%s\" name=\"%s\" value=\"", label, type, name);
    httpd_resp_sendstr_chunk(req, head);
    html_attr(req, val);
    httpd_resp_sendstr_chunk(req, "\"></label>");
}

static void num_field(httpd_req_t *req, const char *label, const char *name, uint32_t v)
{
    char s[16];
    snprintf(s, sizeof s, "%lu", (unsigned long)v);
    field(req, label, name, s, "number");
}

static const char *s_msg = "";

static esp_err_t page_get(httpd_req_t *req)
{
    const phev_v2_config_t *c = &g_cfg;
    httpd_resp_set_type(req, "text/html");
    httpd_resp_sendstr_chunk(req,
        "<!doctype html><html><head><meta name=viewport content=\"width=device-width\"><title>PHEV Remote setup</title>"
        "<style>body{font-family:sans-serif;max-width:520px;margin:auto;padding:1em}label{display:block;margin:.5em 0}"
        "input,select{width:100%;padding:.4em}button{padding:.7em 2em;margin-top:1em}.m{color:#b00}</style></head><body>"
        "<h2>phev-ttgo v2 setup</h2><p class=m>");
    html_attr(req, s_msg);
    httpd_resp_sendstr_chunk(req, "</p><form method=post action=/save><h3>Device</h3>");
    field(req, "Device id", "device_id", c->device_id, "text");
    httpd_resp_sendstr_chunk(req, c->net_mode == PHEV_NET_WIFI_ONLY
        ? "<label>Uplink<select name=net_mode><option value=0>LTE</option><option value=1 selected>WiFi only</option></select></label>"
        : "<label>Uplink<select name=net_mode><option value=0 selected>LTE</option><option value=1>WiFi only</option></select></label>");
    httpd_resp_sendstr_chunk(req, "<h3>Car WiFi</h3>");
    field(req, "Car SSID (REMOTE...)", "car_ssid", c->car_ssid, "text");
    field(req, "Car password (blank = keep)", "car_pass", "", "password");
    httpd_resp_sendstr_chunk(req, "<h3>Home WiFi (WiFi-only mode)</h3>");
    field(req, "Home SSID", "home_ssid", c->home_ssid, "text");
    field(req, "Home password (blank = keep)", "home_pass", "", "password");
    httpd_resp_sendstr_chunk(req, "<h3>Cellular</h3>");
    field(req, "APN", "apn", c->apn, "text");
    httpd_resp_sendstr_chunk(req, "<h3>MQTT</h3>");
    field(req, "Broker URI", "mqtt_uri", c->mqtt_uri, "text");
    field(req, "Username", "mqtt_user", c->mqtt_user, "text");
    field(req, "Password (blank = keep)", "mqtt_pass", "", "password");
    field(req, "Topic prefix", "topic_prefix", c->topic_prefix, "text");
    httpd_resp_sendstr_chunk(req, c->ha_discovery
        ? "<label><input type=checkbox name=ha_discovery value=1 checked style=width:auto> Home Assistant discovery</label>"
        : "<label><input type=checkbox name=ha_discovery value=1 style=width:auto> Home Assistant discovery</label>");
#ifdef CONFIG_PHEV_BOARD_MESHTASTIC_UART
    httpd_resp_sendstr_chunk(req, "<h3>Meshtastic</h3>");
    field(req, "Command PIN (0-16 letters/digits, blank = none)", "mesh_pin", c->mesh_pin, "text");
    num_field(req, "Status interval (s)", "mesh_int", c->mesh_status_interval_s);
#endif
    httpd_resp_sendstr_chunk(req, "<h3>12 V guard &amp; OTA</h3>");
    num_field(req, "Low 12 V sleep (mV)", "low_mv", c->low_12v_sleep_mv);
    num_field(req, "Critical 12 V (mV)", "crit_mv", c->critical_12v_mv);
    num_field(req, "Idle seconds before sleep", "idle_s", c->idle_sleep_s);
    field(req, "OTA URL (https://...)", "ota_url", c->ota_url, "text");
    httpd_resp_sendstr_chunk(req, "<button type=submit>Save &amp; reboot</button></form></body></html>");
    return httpd_resp_sendstr_chunk(req, NULL);
}

static void get_str(const char *body, const char *key, char *dst, size_t len, bool keep_if_empty)
{
    char tmp[256];
    if (httpd_query_key_value(body, key, tmp, sizeof tmp) != ESP_OK) {
        if (!keep_if_empty) dst[0] = '\0';
        return;
    }
    url_decode(tmp);
    if (keep_if_empty && tmp[0] == '\0') return;
    phev_v2_strlcpy(dst, tmp, (unsigned)len);
}

static uint32_t get_u32(const char *body, const char *key, uint32_t def)
{
    char tmp[16];
    if (httpd_query_key_value(body, key, tmp, sizeof tmp) != ESP_OK || !tmp[0]) return def;
    return (uint32_t)strtoul(tmp, NULL, 10);
}

static esp_err_t save_post(httpd_req_t *req)
{
    static char body[2048];
    int total = req->content_len, got = 0;
    if (total <= 0 || total >= (int)sizeof body) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad size");
    while (got < total) {
        int r = httpd_req_recv(req, body + got, (size_t)(total - got));
        if (r <= 0) return ESP_FAIL;
        got += r;
    }
    body[got] = '\0';
    static phev_v2_config_t c;
    c = g_cfg;
    get_str(body, "device_id", c.device_id, sizeof c.device_id, false);
    c.net_mode = get_u32(body, "net_mode", 0) == 1 ? PHEV_NET_WIFI_ONLY : PHEV_NET_LTE;
    get_str(body, "car_ssid", c.car_ssid, sizeof c.car_ssid, false);
    get_str(body, "car_pass", c.car_pass, sizeof c.car_pass, true);
    get_str(body, "home_ssid", c.home_ssid, sizeof c.home_ssid, false);
    get_str(body, "home_pass", c.home_pass, sizeof c.home_pass, true);
    get_str(body, "apn", c.apn, sizeof c.apn, false);
    get_str(body, "mqtt_uri", c.mqtt_uri, sizeof c.mqtt_uri, false);
    get_str(body, "mqtt_user", c.mqtt_user, sizeof c.mqtt_user, false);
    get_str(body, "mqtt_pass", c.mqtt_pass, sizeof c.mqtt_pass, true);
    get_str(body, "topic_prefix", c.topic_prefix, sizeof c.topic_prefix, false);
    get_str(body, "ota_url", c.ota_url, sizeof c.ota_url, false);
    char cb[4];
    c.ha_discovery = httpd_query_key_value(body, "ha_discovery", cb, sizeof cb) == ESP_OK;
    c.low_12v_sleep_mv = get_u32(body, "low_mv", c.low_12v_sleep_mv);
    c.critical_12v_mv = get_u32(body, "crit_mv", c.critical_12v_mv);
    c.idle_sleep_s = get_u32(body, "idle_s", c.idle_sleep_s);
#if defined(CONFIG_PHEV_BOARD_MESHTASTIC_UART)
    c.net_mode = PHEV_NET_MESHTASTIC;
    get_str(body, "mesh_pin", c.mesh_pin, sizeof c.mesh_pin, false);
    c.mesh_status_interval_s = get_u32(body, "mesh_int", c.mesh_status_interval_s);
#elif !defined(CONFIG_PHEV_BOARD_HAS_MODEM)
    c.net_mode = PHEV_NET_WIFI_ONLY;
#endif
    uint32_t e = phev_v2_config_validate(&c);
    if (e) {
        s_msg = phev_v2_config_error_str(e);
        g_cfg = c; /* re-show what was entered */
        return page_get(req);
    }
    if (config_store_save(&c) != ESP_OK) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "NVS write failed");
    httpd_resp_sendstr(req, "<html><body><h2>Saved. Rebooting...</h2></body></html>");
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();
    return ESP_OK;
}

static esp_err_t redirect(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    return httpd_resp_send(req, NULL, 0);
}

void prov_portal_run(void)
{
    wifi_config_t ap = {0};
    strcpy((char *)ap.ap.ssid, AP_SSID);
    ap.ap.ssid_len = strlen(AP_SSID);
    strncpy((char *)ap.ap.password, CONFIG_PHEV_SETUP_AP_PASSWORD, sizeof(ap.ap.password) - 1);
    ap.ap.authmode = strlen(CONFIG_PHEV_SETUP_AP_PASSWORD) >= 8 ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    ap.ap.max_connection = 4;
    ap.ap.channel = 6;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_LOGI(TAG, "setup portal on AP '%s' -> http://192.168.4.1/", AP_SSID);

    httpd_handle_t srv = NULL;
    httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
    hc.uri_match_fn = httpd_uri_match_wildcard;
    hc.stack_size = 8192;
    ESP_ERROR_CHECK(httpd_start(&srv, &hc));
    const httpd_uri_t root = {.uri = "/", .method = HTTP_GET, .handler = page_get};
    const httpd_uri_t save = {.uri = "/save", .method = HTTP_POST, .handler = save_post};
    const httpd_uri_t any = {.uri = "/*", .method = HTTP_GET, .handler = redirect};
    httpd_register_uri_handler(srv, &root);
    httpd_register_uri_handler(srv, &save);
    httpd_register_uri_handler(srv, &any);
    xTaskCreate(dns_task, "dns", 3072, NULL, 5, NULL);
    for (;;) vTaskDelay(pdMS_TO_TICKS(60000));
}
