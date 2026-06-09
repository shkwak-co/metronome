#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "metronome_config.h"

typedef struct {
    int bpm;
    int beats_per_measure;
    int beat_unit;
    bool sound_enabled;
    int led_enabled_mask;
    int beep_hz;
    int beep_ms;
    bool has_sta_credentials;
    char sta_ssid[METRONOME_WIFI_STA_SSID_MAX + 1];
    char sta_password[METRONOME_WIFI_STA_PASSWORD_MAX + 1];
} app_settings_t;

esp_err_t settings_store_init(void);
esp_err_t settings_store_load(app_settings_t *settings);
esp_err_t settings_store_save_metronome(int bpm, int beats_per_measure, int beat_unit,
                                        bool sound_enabled, int led_enabled_mask,
                                        int beep_hz, int beep_ms);
esp_err_t settings_store_save_wifi(const char *ssid, const char *password);
esp_err_t settings_store_clear_wifi(void);
