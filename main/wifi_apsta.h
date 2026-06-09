#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "settings_store.h"

typedef enum {
    WIFI_APSTA_STA_IDLE = 0,
    WIFI_APSTA_STA_CONNECTING,
    WIFI_APSTA_STA_CONNECTED,
    WIFI_APSTA_STA_FAILED,
} wifi_apsta_sta_status_t;

typedef struct {
    char ap_ssid[METRONOME_WIFI_STA_SSID_MAX + 1];
    char ap_ip[16];
    uint8_t ap_clients;
    bool sta_has_credentials;
    wifi_apsta_sta_status_t sta_status;
    char sta_ssid[METRONOME_WIFI_STA_SSID_MAX + 1];
    char sta_ip[16];
    int rssi;
    int retry_count;
} wifi_apsta_status_t;

esp_err_t wifi_apsta_start(const app_settings_t *settings);
esp_err_t wifi_apsta_save_sta_credentials(const char *ssid, const char *password);
esp_err_t wifi_apsta_clear_sta_credentials(void);
esp_err_t wifi_apsta_scan_json(char *buffer, size_t buffer_len);
void wifi_apsta_get_status(wifi_apsta_status_t *status);
const char *wifi_apsta_status_to_string(wifi_apsta_sta_status_t status);
