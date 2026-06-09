#include "web_ui.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_http_server.h"
#include "esp_log.h"
#include "led_control.h"
#include "metronome.h"
#include "metronome_config.h"
#include "settings_store.h"
#include "wifi_apsta.h"

#define STATE_JSON_LEN 1024
#define SCAN_JSON_LEN 4096

extern const unsigned char ui_index_html_start[] asm("_binary_index_html_start");
extern const unsigned char ui_index_html_end[] asm("_binary_index_html_end");
extern const unsigned char ui_app_css_start[] asm("_binary_app_css_start");
extern const unsigned char ui_app_css_end[] asm("_binary_app_css_end");
extern const unsigned char ui_app_js_start[] asm("_binary_app_js_start");
extern const unsigned char ui_app_js_end[] asm("_binary_app_js_end");

static const char *TAG = "web_ui";
static httpd_handle_t s_server;

typedef struct {
    const unsigned char *start;
    const unsigned char *end;
    const char *content_type;
} embedded_asset_t;

static esp_err_t send_asset(httpd_req_t *req, const embedded_asset_t *asset)
{
    httpd_resp_set_type(req, asset->content_type);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, (const char *)asset->start, asset->end - asset->start);
}

static esp_err_t index_handler(httpd_req_t *req)
{
    embedded_asset_t asset = {
        .start = ui_index_html_start,
        .end = ui_index_html_end,
        .content_type = "text/html; charset=utf-8",
    };
    return send_asset(req, &asset);
}

static esp_err_t css_handler(httpd_req_t *req)
{
    embedded_asset_t asset = {
        .start = ui_app_css_start,
        .end = ui_app_css_end,
        .content_type = "text/css; charset=utf-8",
    };
    return send_asset(req, &asset);
}

static esp_err_t js_handler(httpd_req_t *req)
{
    embedded_asset_t asset = {
        .start = ui_app_js_start,
        .end = ui_app_js_end,
        .content_type = "application/javascript; charset=utf-8",
    };
    return send_asset(req, &asset);
}

static esp_err_t send_json(httpd_req_t *req, const char *json)
{
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
}

static esp_err_t send_json_error(httpd_req_t *req, const char *status, const char *message)
{
    char response[128];
    snprintf(response, sizeof(response), "{\"error\":\"%s\"}", message);
    httpd_resp_set_status(req, status);
    return send_json(req, response);
}

static const char *skip_ws(const char *cursor)
{
    while (cursor != NULL && *cursor != '\0' && isspace((unsigned char)*cursor)) {
        cursor++;
    }
    return cursor;
}

static const char *json_value_for_key(const char *json, const char *key)
{
    char pattern[64];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);

    const char *cursor = strstr(json, pattern);
    if (cursor == NULL) {
        return NULL;
    }

    cursor += strlen(pattern);
    cursor = skip_ws(cursor);
    if (cursor == NULL || *cursor != ':') {
        return NULL;
    }
    return skip_ws(cursor + 1);
}

static bool json_get_int(const char *json, const char *key, int *value)
{
    const char *cursor = json_value_for_key(json, key);
    if (cursor == NULL || value == NULL) {
        return false;
    }

    char *end = NULL;
    long parsed = strtol(cursor, &end, 10);
    if (end == cursor) {
        return false;
    }
    *value = (int)parsed;
    return true;
}

static bool json_get_bool(const char *json, const char *key, bool *value)
{
    const char *cursor = json_value_for_key(json, key);
    if (cursor == NULL || value == NULL) {
        return false;
    }

    if (strncmp(cursor, "true", 4) == 0) {
        *value = true;
        return true;
    }
    if (strncmp(cursor, "false", 5) == 0) {
        *value = false;
        return true;
    }
    if (*cursor == '1' || *cursor == '0') {
        *value = *cursor == '1';
        return true;
    }
    return false;
}

static bool json_get_string(const char *json, const char *key, char *out, size_t out_len)
{
    const char *cursor = json_value_for_key(json, key);
    if (cursor == NULL || out == NULL || out_len == 0 || *cursor != '"') {
        return false;
    }

    cursor++;
    size_t used = 0;
    while (*cursor != '\0' && *cursor != '"') {
        char ch = *cursor++;
        if (ch == '\\') {
            ch = *cursor++;
            switch (ch) {
            case '"':
            case '\\':
            case '/':
                break;
            case 'b':
                ch = '\b';
                break;
            case 'f':
                ch = '\f';
                break;
            case 'n':
                ch = '\n';
                break;
            case 'r':
                ch = '\r';
                break;
            case 't':
                ch = '\t';
                break;
            case 'u':
                for (int i = 0; i < 4 && isxdigit((unsigned char)*cursor); ++i) {
                    cursor++;
                }
                ch = '?';
                break;
            default:
                return false;
            }
        }

        if (used + 1 >= out_len) {
            return false;
        }
        out[used++] = ch;
    }

    if (*cursor != '"') {
        return false;
    }
    out[used] = '\0';
    return true;
}

static void json_escape_into(char *out, size_t out_len, const char *input)
{
    if (out_len == 0) {
        return;
    }

    size_t used = 0;
    const unsigned char *cursor = (const unsigned char *)(input != NULL ? input : "");
    while (*cursor != '\0' && used + 1 < out_len) {
        const char *escape = NULL;
        switch (*cursor) {
        case '"':
            escape = "\\\"";
            break;
        case '\\':
            escape = "\\\\";
            break;
        case '\n':
            escape = "\\n";
            break;
        case '\r':
            escape = "\\r";
            break;
        case '\t':
            escape = "\\t";
            break;
        default:
            break;
        }

        if (escape != NULL) {
            size_t escape_len = strlen(escape);
            if (used + escape_len >= out_len) {
                break;
            }
            memcpy(out + used, escape, escape_len);
            used += escape_len;
        } else if (*cursor >= 0x20) {
            out[used++] = (char)*cursor;
        }
        cursor++;
    }
    out[used] = '\0';
}

static esp_err_t build_state_json(char *buffer, size_t buffer_len)
{
    metronome_state_t metronome;
    wifi_apsta_status_t wifi;
    metronome_get_state(&metronome);
    wifi_apsta_get_status(&wifi);

    char ap_ssid[96];
    char ap_ip[32];
    char sta_ssid[96];
    char sta_ip[32];
    char led_color[16];
    json_escape_into(ap_ssid, sizeof(ap_ssid), wifi.ap_ssid);
    json_escape_into(ap_ip, sizeof(ap_ip), wifi.ap_ip);
    json_escape_into(sta_ssid, sizeof(sta_ssid), wifi.sta_ssid);
    json_escape_into(sta_ip, sizeof(sta_ip), wifi.sta_ip);
    json_escape_into(led_color, sizeof(led_color), led_control_color_name(metronome.current_led));

    int written = snprintf(buffer, buffer_len,
                           "{"
                           "\"running\":%s,"
                           "\"bpm\":%d,"
                           "\"beats_per_measure\":%d,"
                           "\"beat_unit\":%d,"
                           "\"beat_index\":%d,"
                           "\"sound_enabled\":%s,"
                           "\"led_enabled_mask\":%d,"
                           "\"current_led\":%d,"
                           "\"led_color\":\"%s\","
                           "\"beep_hz\":%d,"
                           "\"beep_ms\":%d,"
                           "\"limits\":{"
                           "\"min_bpm\":%d,\"max_bpm\":%d,"
                           "\"min_beep_hz\":%d,\"max_beep_hz\":%d,"
                           "\"min_beep_ms\":%d,\"max_beep_ms\":%d"
                           "},"
                           "\"wifi\":{"
                           "\"ap_ssid\":\"%s\","
                           "\"ap_ip\":\"%s\","
                           "\"ap_clients\":%u,"
                           "\"sta_has_credentials\":%s,"
                           "\"sta_status\":\"%s\","
                           "\"sta_ssid\":\"%s\","
                           "\"sta_ip\":\"%s\","
                           "\"rssi\":%d,"
                           "\"retry_count\":%d"
                           "}"
                           "}",
                           metronome.running ? "true" : "false",
                           metronome.bpm,
                           metronome.beats_per_measure,
                           metronome.beat_unit,
                           metronome.beat_index,
                           metronome.sound_enabled ? "true" : "false",
                           metronome.led_enabled_mask,
                           metronome.current_led,
                           led_color,
                           metronome.beep_hz,
                           metronome.beep_ms,
                           METRONOME_MIN_BPM,
                           METRONOME_MAX_BPM,
                           METRONOME_MIN_BEEP_HZ,
                           METRONOME_MAX_BEEP_HZ,
                           METRONOME_MIN_BEEP_MS,
                           METRONOME_MAX_BEEP_MS,
                           ap_ssid,
                           ap_ip,
                           wifi.ap_clients,
                           wifi.sta_has_credentials ? "true" : "false",
                           wifi_apsta_status_to_string(wifi.sta_status),
                           sta_ssid,
                           sta_ip,
                           wifi.rssi,
                           wifi.retry_count);

    if (written < 0 || (size_t)written >= buffer_len) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static esp_err_t send_state(httpd_req_t *req)
{
    char response[STATE_JSON_LEN];
    esp_err_t ret = build_state_json(response, sizeof(response));
    if (ret != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", "state_failed");
    }
    return send_json(req, response);
}

static esp_err_t read_body(httpd_req_t *req, char *buffer, size_t buffer_len)
{
    if (req->content_len >= buffer_len) {
        return ESP_ERR_INVALID_SIZE;
    }

    int remaining = req->content_len;
    int received = 0;
    while (remaining > 0) {
        int ret = httpd_req_recv(req, buffer + received, remaining);
        if (ret <= 0) {
            if (ret == HTTPD_SOCK_ERR_TIMEOUT) {
                continue;
            }
            return ESP_FAIL;
        }
        received += ret;
        remaining -= ret;
    }
    buffer[received] = '\0';
    return ESP_OK;
}

static esp_err_t state_handler(httpd_req_t *req)
{
    return send_state(req);
}

static esp_err_t metronome_handler(httpd_req_t *req)
{
    char body[METRONOME_HTTP_MAX_BODY];
    esp_err_t ret = read_body(req, body, sizeof(body));
    if (ret != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_body");
    }

    metronome_state_t state;
    metronome_get_state(&state);

    bool running = state.running;
    int bpm = state.bpm;
    int beats_per_measure = state.beats_per_measure;
    int beat_unit = state.beat_unit;
    bool sound_enabled = state.sound_enabled;
    int led_enabled_mask = state.led_enabled_mask;
    int beep_hz = state.beep_hz;
    int beep_ms = state.beep_ms;

    (void)json_get_bool(body, "running", &running);
    (void)json_get_int(body, "bpm", &bpm);
    (void)json_get_int(body, "beats_per_measure", &beats_per_measure);
    (void)json_get_int(body, "beat_unit", &beat_unit);
    (void)json_get_bool(body, "sound_enabled", &sound_enabled);
    (void)json_get_int(body, "led_enabled_mask", &led_enabled_mask);
    (void)json_get_int(body, "beep_hz", &beep_hz);
    (void)json_get_int(body, "beep_ms", &beep_ms);

    ret = metronome_apply_settings(running, bpm, beats_per_measure, beat_unit,
                                   sound_enabled, led_enabled_mask, beep_hz, beep_ms);
    if (ret != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", "metronome_failed");
    }

    metronome_get_state(&state);
    (void)settings_store_save_metronome(state.bpm, state.beats_per_measure, state.beat_unit,
                                        state.sound_enabled, state.led_enabled_mask,
                                        state.beep_hz, state.beep_ms);
    return send_state(req);
}

static esp_err_t wifi_scan_handler(httpd_req_t *req)
{
    char *response = malloc(SCAN_JSON_LEN);
    if (response == NULL) {
        return send_json_error(req, "500 Internal Server Error", "no_memory");
    }

    esp_err_t ret = wifi_apsta_scan_json(response, SCAN_JSON_LEN);
    if (ret != ESP_OK) {
        free(response);
        return send_json_error(req, "503 Service Unavailable", "scan_failed");
    }

    ret = send_json(req, response);
    free(response);
    return ret;
}

static esp_err_t wifi_save_handler(httpd_req_t *req)
{
    char body[METRONOME_HTTP_MAX_BODY];
    char ssid[METRONOME_WIFI_STA_SSID_MAX + 1] = {0};
    char password[METRONOME_WIFI_STA_PASSWORD_MAX + 1] = {0};

    esp_err_t ret = read_body(req, body, sizeof(body));
    if (ret != ESP_OK ||
        !json_get_string(body, "ssid", ssid, sizeof(ssid)) ||
        !json_get_string(body, "password", password, sizeof(password)) ||
        ssid[0] == '\0') {
        return send_json_error(req, "400 Bad Request", "invalid_wifi");
    }

    ret = wifi_apsta_save_sta_credentials(ssid, password);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Wi-Fi save failed: %s", esp_err_to_name(ret));
        return send_json_error(req, "500 Internal Server Error", "wifi_save_failed");
    }

    return send_state(req);
}

static esp_err_t wifi_clear_handler(httpd_req_t *req)
{
    esp_err_t ret = wifi_apsta_clear_sta_credentials();
    if (ret != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", "wifi_clear_failed");
    }
    return send_state(req);
}

static esp_err_t not_found_handler(httpd_req_t *req, httpd_err_code_t err)
{
    (void)err;
    if (strncmp(req->uri, "/api/", 5) == 0) {
        return send_json_error(req, "404 Not Found", "not_found");
    }

    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/");
    return httpd_resp_sendstr(req, "Redirect");
}

esp_err_t web_ui_start(void)
{
    if (s_server != NULL) {
        return ESP_OK;
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.lru_purge_enable = true;
    config.max_uri_handlers = 10;
    config.recv_wait_timeout = 5;
    config.send_wait_timeout = 5;

    esp_err_t ret = httpd_start(&s_server, &config);
    if (ret != ESP_OK) {
        return ret;
    }

    const httpd_uri_t root = {
        .uri = "/",
        .method = HTTP_GET,
        .handler = index_handler,
    };
    const httpd_uri_t css = {
        .uri = "/app.css",
        .method = HTTP_GET,
        .handler = css_handler,
    };
    const httpd_uri_t js = {
        .uri = "/app.js",
        .method = HTTP_GET,
        .handler = js_handler,
    };
    const httpd_uri_t state = {
        .uri = "/api/state",
        .method = HTTP_GET,
        .handler = state_handler,
    };
    const httpd_uri_t metronome = {
        .uri = "/api/metronome",
        .method = HTTP_POST,
        .handler = metronome_handler,
    };
    const httpd_uri_t wifi_scan = {
        .uri = "/api/wifi/scan",
        .method = HTTP_GET,
        .handler = wifi_scan_handler,
    };
    const httpd_uri_t wifi_save = {
        .uri = "/api/wifi",
        .method = HTTP_POST,
        .handler = wifi_save_handler,
    };
    const httpd_uri_t wifi_clear = {
        .uri = "/api/wifi/clear",
        .method = HTTP_POST,
        .handler = wifi_clear_handler,
    };

    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &root));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &css));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &js));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &state));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &metronome));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &wifi_scan));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &wifi_save));
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &wifi_clear));
    ESP_ERROR_CHECK(httpd_register_err_handler(s_server, HTTPD_404_NOT_FOUND, not_found_handler));

    ESP_LOGI(TAG, "HTTP UI started");
    return ESP_OK;
}
