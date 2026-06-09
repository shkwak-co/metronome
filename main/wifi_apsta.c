#include "wifi_apsta.h"

#include <ctype.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lwip/inet.h"
#include "settings_store.h"

static const char *TAG = "wifi_apsta";

static SemaphoreHandle_t s_status_mutex;
static SemaphoreHandle_t s_scan_mutex;
static esp_netif_t *s_ap_netif;
static esp_netif_t *s_sta_netif;
static wifi_apsta_status_t s_status;
static char s_sta_password[METRONOME_WIFI_STA_PASSWORD_MAX + 1];
static bool s_wifi_started;

static void copy_string(char *dest, size_t dest_len, const char *source)
{
    if (dest_len == 0) {
        return;
    }
    snprintf(dest, dest_len, "%s", source != NULL ? source : "");
}

static bool validate_wifi_string(const char *value, size_t max_len, bool allow_empty)
{
    if (value == NULL) {
        return allow_empty;
    }
    size_t len = strlen(value);
    return (allow_empty || len > 0) && len <= max_len;
}

static void status_set_sta_credentials_locked(const char *ssid, const char *password)
{
    copy_string(s_status.sta_ssid, sizeof(s_status.sta_ssid), ssid);
    copy_string(s_sta_password, sizeof(s_sta_password), password);
    s_status.sta_has_credentials = s_status.sta_ssid[0] != '\0';
    s_status.sta_status = s_status.sta_has_credentials ? WIFI_APSTA_STA_CONNECTING : WIFI_APSTA_STA_IDLE;
    s_status.sta_ip[0] = '\0';
    s_status.rssi = 0;
    s_status.retry_count = 0;
}

static esp_err_t configure_sta(const char *ssid, const char *password)
{
    if (!validate_wifi_string(ssid, sizeof(((wifi_sta_config_t *)0)->ssid), false) ||
        !validate_wifi_string(password, sizeof(((wifi_sta_config_t *)0)->password), true)) {
        return ESP_ERR_INVALID_ARG;
    }

    wifi_config_t sta_config = {0};
    memcpy(sta_config.sta.ssid, ssid, strlen(ssid));
    if (password != NULL) {
        memcpy(sta_config.sta.password, password, strlen(password));
    }
    sta_config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    sta_config.sta.failure_retry_cnt = METRONOME_WIFI_MAX_RETRY;
    sta_config.sta.threshold.authmode = WIFI_AUTH_OPEN;
    sta_config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;

    return esp_wifi_set_config(WIFI_IF_STA, &sta_config);
}

static void update_ap_ip(void)
{
    if (s_ap_netif == NULL) {
        return;
    }

    esp_netif_ip_info_t ip_info;
    if (esp_netif_get_ip_info(s_ap_netif, &ip_info) == ESP_OK) {
        inet_ntoa_r(ip_info.ip.addr, s_status.ap_ip, sizeof(s_status.ap_ip));
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    (void)arg;

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        xSemaphoreTake(s_status_mutex, portMAX_DELAY);
        bool should_connect = s_status.sta_has_credentials;
        if (should_connect) {
            s_status.sta_status = WIFI_APSTA_STA_CONNECTING;
        }
        xSemaphoreGive(s_status_mutex);

        if (should_connect) {
            (void)esp_wifi_connect();
        }
        return;
    }

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        bool retry = false;

        xSemaphoreTake(s_status_mutex, portMAX_DELAY);
        s_status.sta_ip[0] = '\0';
        s_status.rssi = 0;
        if (s_status.sta_has_credentials && s_status.retry_count < METRONOME_WIFI_MAX_RETRY) {
            s_status.retry_count++;
            s_status.sta_status = WIFI_APSTA_STA_CONNECTING;
            retry = true;
        } else if (s_status.sta_has_credentials) {
            s_status.sta_status = WIFI_APSTA_STA_FAILED;
        } else {
            s_status.sta_status = WIFI_APSTA_STA_IDLE;
        }
        xSemaphoreGive(s_status_mutex);

        if (retry) {
            (void)esp_wifi_connect();
        }
        return;
    }

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STACONNECTED) {
        xSemaphoreTake(s_status_mutex, portMAX_DELAY);
        if (s_status.ap_clients < UINT8_MAX) {
            s_status.ap_clients++;
        }
        xSemaphoreGive(s_status_mutex);
        return;
    }

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STADISCONNECTED) {
        xSemaphoreTake(s_status_mutex, portMAX_DELAY);
        if (s_status.ap_clients > 0) {
            s_status.ap_clients--;
        }
        xSemaphoreGive(s_status_mutex);
        return;
    }

    if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        xSemaphoreTake(s_status_mutex, portMAX_DELAY);
        inet_ntoa_r(event->ip_info.ip.addr, s_status.sta_ip, sizeof(s_status.sta_ip));
        s_status.sta_status = WIFI_APSTA_STA_CONNECTED;
        s_status.retry_count = 0;
        xSemaphoreGive(s_status_mutex);
        ESP_LOGI(TAG, "STA connected with IP %s", s_status.sta_ip);
    }
}

static esp_err_t configure_softap(void)
{
    uint8_t mac[6] = {0};
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP));

    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    snprintf(s_status.ap_ssid, sizeof(s_status.ap_ssid), "Matronome-%02X%02X", mac[4], mac[5]);
    update_ap_ip();
    xSemaphoreGive(s_status_mutex);

    wifi_config_t ap_config = {0};
    copy_string((char *)ap_config.ap.ssid, sizeof(ap_config.ap.ssid), s_status.ap_ssid);
    copy_string((char *)ap_config.ap.password, sizeof(ap_config.ap.password), METRONOME_SOFTAP_PASSWORD);
    ap_config.ap.ssid_len = strlen(s_status.ap_ssid);
    ap_config.ap.channel = METRONOME_SOFTAP_CHANNEL;
    ap_config.ap.max_connection = METRONOME_SOFTAP_MAX_CONN;
    ap_config.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap_config.ap.pmf_cfg.required = false;

    if (strlen(METRONOME_SOFTAP_PASSWORD) == 0) {
        ap_config.ap.authmode = WIFI_AUTH_OPEN;
    }

    return esp_wifi_set_config(WIFI_IF_AP, &ap_config);
}

esp_err_t wifi_apsta_start(const app_settings_t *settings)
{
    if (s_wifi_started) {
        return ESP_OK;
    }

    s_status_mutex = xSemaphoreCreateMutex();
    s_scan_mutex = xSemaphoreCreateMutex();
    if (s_status_mutex == NULL || s_scan_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }

    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    memset(&s_status, 0, sizeof(s_status));
    copy_string(s_status.ap_ip, sizeof(s_status.ap_ip), "192.168.4.1");
    if (settings != NULL && settings->has_sta_credentials) {
        status_set_sta_credentials_locked(settings->sta_ssid, settings->sta_password);
    } else {
        s_status.sta_status = WIFI_APSTA_STA_IDLE;
    }
    xSemaphoreGive(s_status_mutex);

    esp_err_t ret = esp_netif_init();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        return ret;
    }

    ret = esp_event_loop_create_default();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        return ret;
    }

    s_ap_netif = esp_netif_create_default_wifi_ap();
    s_sta_netif = esp_netif_create_default_wifi_sta();
    if (s_ap_netif == NULL || s_sta_netif == NULL) {
        return ESP_ERR_NO_MEM;
    }

    wifi_init_config_t wifi_init_config = WIFI_INIT_CONFIG_DEFAULT();
    ret = esp_wifi_init(&wifi_init_config);
    if (ret != ESP_OK) {
        return ret;
    }

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                        &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                        &wifi_event_handler, NULL, NULL));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(configure_softap());

    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    bool has_credentials = s_status.sta_has_credentials;
    char ssid[sizeof(s_status.sta_ssid)];
    char password[sizeof(s_sta_password)];
    copy_string(ssid, sizeof(ssid), s_status.sta_ssid);
    copy_string(password, sizeof(password), s_sta_password);
    xSemaphoreGive(s_status_mutex);

    if (has_credentials) {
        ret = configure_sta(ssid, password);
        if (ret != ESP_OK) {
            return ret;
        }
    }

    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    ret = esp_wifi_start();
    if (ret != ESP_OK) {
        return ret;
    }

    s_wifi_started = true;
    ESP_LOGI(TAG, "SoftAP ready: SSID=%s password=%s IP=%s",
             s_status.ap_ssid, METRONOME_SOFTAP_PASSWORD, s_status.ap_ip);
    return ESP_OK;
}

esp_err_t wifi_apsta_save_sta_credentials(const char *ssid, const char *password)
{
    if (!s_wifi_started ||
        !validate_wifi_string(ssid, METRONOME_WIFI_STA_SSID_MAX, false) ||
        !validate_wifi_string(password, METRONOME_WIFI_STA_PASSWORD_MAX, true)) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t ret = settings_store_save_wifi(ssid, password != NULL ? password : "");
    if (ret != ESP_OK) {
        return ret;
    }

    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    s_status.sta_has_credentials = false;
    s_status.sta_status = WIFI_APSTA_STA_IDLE;
    s_status.retry_count = 0;
    xSemaphoreGive(s_status_mutex);

    (void)esp_wifi_disconnect();
    ret = configure_sta(ssid, password != NULL ? password : "");
    if (ret != ESP_OK) {
        return ret;
    }

    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    status_set_sta_credentials_locked(ssid, password);
    xSemaphoreGive(s_status_mutex);

    return esp_wifi_connect();
}

esp_err_t wifi_apsta_clear_sta_credentials(void)
{
    if (!s_wifi_started) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t ret = settings_store_clear_wifi();
    if (ret != ESP_OK) {
        return ret;
    }

    (void)esp_wifi_disconnect();

    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    status_set_sta_credentials_locked("", "");
    s_status.sta_status = WIFI_APSTA_STA_IDLE;
    xSemaphoreGive(s_status_mutex);

    return ESP_OK;
}

static bool appendf(char *buffer, size_t buffer_len, size_t *used, const char *format, ...)
{
    if (*used >= buffer_len) {
        return false;
    }

    va_list args;
    va_start(args, format);
    int written = vsnprintf(buffer + *used, buffer_len - *used, format, args);
    va_end(args);

    if (written < 0 || (size_t)written >= buffer_len - *used) {
        return false;
    }
    *used += written;
    return true;
}

static bool append_json_escaped(char *buffer, size_t buffer_len, size_t *used, const char *text)
{
    if (!appendf(buffer, buffer_len, used, "\"")) {
        return false;
    }

    const unsigned char *cursor = (const unsigned char *)(text != NULL ? text : "");
    while (*cursor != '\0') {
        switch (*cursor) {
        case '\"':
            if (!appendf(buffer, buffer_len, used, "\\\"")) {
                return false;
            }
            break;
        case '\\':
            if (!appendf(buffer, buffer_len, used, "\\\\")) {
                return false;
            }
            break;
        case '\b':
            if (!appendf(buffer, buffer_len, used, "\\b")) {
                return false;
            }
            break;
        case '\f':
            if (!appendf(buffer, buffer_len, used, "\\f")) {
                return false;
            }
            break;
        case '\n':
            if (!appendf(buffer, buffer_len, used, "\\n")) {
                return false;
            }
            break;
        case '\r':
            if (!appendf(buffer, buffer_len, used, "\\r")) {
                return false;
            }
            break;
        case '\t':
            if (!appendf(buffer, buffer_len, used, "\\t")) {
                return false;
            }
            break;
        default:
            if (*cursor >= 0x20) {
                if (!appendf(buffer, buffer_len, used, "%c", *cursor)) {
                    return false;
                }
            } else if (!appendf(buffer, buffer_len, used, "\\u%04x", *cursor)) {
                return false;
            }
            break;
        }
        cursor++;
    }

    return appendf(buffer, buffer_len, used, "\"");
}

static const char *auth_mode_to_string(wifi_auth_mode_t authmode)
{
    switch (authmode) {
    case WIFI_AUTH_OPEN:
        return "OPEN";
    case WIFI_AUTH_WEP:
        return "WEP";
    case WIFI_AUTH_WPA_PSK:
        return "WPA";
    case WIFI_AUTH_WPA2_PSK:
        return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:
        return "WPA/WPA2";
    case WIFI_AUTH_WPA2_ENTERPRISE:
        return "WPA2-ENT";
    case WIFI_AUTH_WPA3_PSK:
        return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:
        return "WPA2/WPA3";
    default:
        return "SECURE";
    }
}

esp_err_t wifi_apsta_scan_json(char *buffer, size_t buffer_len)
{
    if (buffer == NULL || buffer_len == 0 || !s_wifi_started) {
        return ESP_ERR_INVALID_ARG;
    }

    if (xSemaphoreTake(s_scan_mutex, pdMS_TO_TICKS(15000)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    wifi_scan_config_t scan_config = {
        .show_hidden = false,
    };

    esp_err_t ret = esp_wifi_scan_start(&scan_config, true);
    if (ret != ESP_OK) {
        xSemaphoreGive(s_scan_mutex);
        return ret;
    }

    uint16_t ap_count = METRONOME_WIFI_SCAN_MAX_AP;
    wifi_ap_record_t records[METRONOME_WIFI_SCAN_MAX_AP] = {0};
    ret = esp_wifi_scan_get_ap_records(&ap_count, records);
    xSemaphoreGive(s_scan_mutex);
    if (ret != ESP_OK) {
        return ret;
    }

    size_t used = 0;
    if (!appendf(buffer, buffer_len, &used, "{\"networks\":[")) {
        return ESP_ERR_NO_MEM;
    }

    for (uint16_t i = 0; i < ap_count; ++i) {
        if (i > 0 && !appendf(buffer, buffer_len, &used, ",")) {
            return ESP_ERR_NO_MEM;
        }
        if (!appendf(buffer, buffer_len, &used, "{\"ssid\":")) {
            return ESP_ERR_NO_MEM;
        }
        if (!append_json_escaped(buffer, buffer_len, &used, (const char *)records[i].ssid)) {
            return ESP_ERR_NO_MEM;
        }
        if (!appendf(buffer, buffer_len, &used,
                     ",\"rssi\":%d,\"auth\":", records[i].rssi)) {
            return ESP_ERR_NO_MEM;
        }
        if (!append_json_escaped(buffer, buffer_len, &used, auth_mode_to_string(records[i].authmode))) {
            return ESP_ERR_NO_MEM;
        }
        if (!appendf(buffer, buffer_len, &used,
                     ",\"secure\":%s}", records[i].authmode == WIFI_AUTH_OPEN ? "false" : "true")) {
            return ESP_ERR_NO_MEM;
        }
    }

    if (!appendf(buffer, buffer_len, &used, "]}")) {
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}

void wifi_apsta_get_status(wifi_apsta_status_t *status)
{
    if (status == NULL || s_status_mutex == NULL) {
        return;
    }

    xSemaphoreTake(s_status_mutex, portMAX_DELAY);
    memcpy(status, &s_status, sizeof(*status));
    xSemaphoreGive(s_status_mutex);

    if (status->sta_status == WIFI_APSTA_STA_CONNECTED) {
        wifi_ap_record_t ap_info;
        if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
            status->rssi = ap_info.rssi;
        }
    }
}

const char *wifi_apsta_status_to_string(wifi_apsta_sta_status_t status)
{
    switch (status) {
    case WIFI_APSTA_STA_IDLE:
        return "idle";
    case WIFI_APSTA_STA_CONNECTING:
        return "connecting";
    case WIFI_APSTA_STA_CONNECTED:
        return "connected";
    case WIFI_APSTA_STA_FAILED:
        return "failed";
    default:
        return "unknown";
    }
}
