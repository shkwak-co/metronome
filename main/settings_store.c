#include "settings_store.h"

#include <string.h>
#include "nvs.h"
#include "nvs_flash.h"

#define SETTINGS_NAMESPACE "metronome"
#define KEY_BPM "bpm"
#define KEY_BEATS_PER_MEASURE "beats"
#define KEY_BEAT_UNIT "beat_unit"
#define KEY_SOUND_ENABLED "sound_on"
#define KEY_LED_ENABLED_MASK "led_mask"
#define KEY_BEEP_HZ "beep_hz"
#define KEY_BEEP_MS "beep_ms"
#define KEY_STA_SSID "sta_ssid"
#define KEY_STA_PASS "sta_pass"

static int clamp_int(int value, int min_value, int max_value)
{
    if (value < min_value) {
        return min_value;
    }
    if (value > max_value) {
        return max_value;
    }
    return value;
}

static int sanitize_beat_unit(int value)
{
    return value == 8 ? 8 : 4;
}

static void settings_store_defaults(app_settings_t *settings)
{
    memset(settings, 0, sizeof(*settings));
    settings->bpm = METRONOME_DEFAULT_BPM;
    settings->beats_per_measure = METRONOME_DEFAULT_BEATS_PER_MEASURE;
    settings->beat_unit = METRONOME_DEFAULT_BEAT_UNIT;
    settings->sound_enabled = true;
    settings->led_enabled_mask = METRONOME_LED_ALL_ENABLED_MASK;
    settings->beep_hz = METRONOME_DEFAULT_BEEP_HZ;
    settings->beep_ms = METRONOME_DEFAULT_BEEP_MS;
}

esp_err_t settings_store_init(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    return ret;
}

esp_err_t settings_store_load(app_settings_t *settings)
{
    if (settings == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    settings_store_defaults(settings);

    nvs_handle_t handle;
    esp_err_t ret = nvs_open(SETTINGS_NAMESPACE, NVS_READONLY, &handle);
    if (ret == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    if (ret != ESP_OK) {
        return ret;
    }

    int32_t value = 0;
    if (nvs_get_i32(handle, KEY_BPM, &value) == ESP_OK) {
        settings->bpm = clamp_int(value, METRONOME_MIN_BPM, METRONOME_MAX_BPM);
    }
    if (nvs_get_i32(handle, KEY_BEATS_PER_MEASURE, &value) == ESP_OK) {
        settings->beats_per_measure = clamp_int(value,
                                                METRONOME_MIN_BEATS_PER_MEASURE,
                                                METRONOME_MAX_BEATS_PER_MEASURE);
    }
    if (nvs_get_i32(handle, KEY_BEAT_UNIT, &value) == ESP_OK) {
        settings->beat_unit = sanitize_beat_unit(value);
    }
    if (nvs_get_i32(handle, KEY_SOUND_ENABLED, &value) == ESP_OK) {
        settings->sound_enabled = value != 0;
    }
    if (nvs_get_i32(handle, KEY_LED_ENABLED_MASK, &value) == ESP_OK) {
        settings->led_enabled_mask = value & METRONOME_LED_ALL_ENABLED_MASK;
    }
    if (nvs_get_i32(handle, KEY_BEEP_HZ, &value) == ESP_OK) {
        settings->beep_hz = clamp_int(value, METRONOME_MIN_BEEP_HZ, METRONOME_MAX_BEEP_HZ);
    }
    if (nvs_get_i32(handle, KEY_BEEP_MS, &value) == ESP_OK) {
        settings->beep_ms = clamp_int(value, METRONOME_MIN_BEEP_MS, METRONOME_MAX_BEEP_MS);
    }

    size_t ssid_len = sizeof(settings->sta_ssid);
    if (nvs_get_str(handle, KEY_STA_SSID, settings->sta_ssid, &ssid_len) == ESP_OK &&
        settings->sta_ssid[0] != '\0') {
        size_t pass_len = sizeof(settings->sta_password);
        (void)nvs_get_str(handle, KEY_STA_PASS, settings->sta_password, &pass_len);
        settings->has_sta_credentials = true;
    }

    nvs_close(handle);
    return ESP_OK;
}

esp_err_t settings_store_save_metronome(int bpm, int beats_per_measure, int beat_unit,
                                        bool sound_enabled, int led_enabled_mask,
                                        int beep_hz, int beep_ms)
{
    nvs_handle_t handle;
    esp_err_t ret = nvs_open(SETTINGS_NAMESPACE, NVS_READWRITE, &handle);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = nvs_set_i32(handle, KEY_BPM, clamp_int(bpm, METRONOME_MIN_BPM, METRONOME_MAX_BPM));
    if (ret == ESP_OK) {
        ret = nvs_set_i32(handle, KEY_BEATS_PER_MEASURE,
                          clamp_int(beats_per_measure,
                                    METRONOME_MIN_BEATS_PER_MEASURE,
                                    METRONOME_MAX_BEATS_PER_MEASURE));
    }
    if (ret == ESP_OK) {
        ret = nvs_set_i32(handle, KEY_BEAT_UNIT, sanitize_beat_unit(beat_unit));
    }
    if (ret == ESP_OK) {
        ret = nvs_set_i32(handle, KEY_SOUND_ENABLED, sound_enabled ? 1 : 0);
    }
    if (ret == ESP_OK) {
        ret = nvs_set_i32(handle, KEY_LED_ENABLED_MASK,
                          led_enabled_mask & METRONOME_LED_ALL_ENABLED_MASK);
    }
    if (ret == ESP_OK) {
        ret = nvs_set_i32(handle, KEY_BEEP_HZ,
                          clamp_int(beep_hz, METRONOME_MIN_BEEP_HZ, METRONOME_MAX_BEEP_HZ));
    }
    if (ret == ESP_OK) {
        ret = nvs_set_i32(handle, KEY_BEEP_MS,
                          clamp_int(beep_ms, METRONOME_MIN_BEEP_MS, METRONOME_MAX_BEEP_MS));
    }
    if (ret == ESP_OK) {
        ret = nvs_commit(handle);
    }

    nvs_close(handle);
    return ret;
}

esp_err_t settings_store_save_wifi(const char *ssid, const char *password)
{
    if (ssid == NULL || ssid[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t handle;
    esp_err_t ret = nvs_open(SETTINGS_NAMESPACE, NVS_READWRITE, &handle);
    if (ret != ESP_OK) {
        return ret;
    }

    ret = nvs_set_str(handle, KEY_STA_SSID, ssid);
    if (ret == ESP_OK) {
        ret = nvs_set_str(handle, KEY_STA_PASS, password != NULL ? password : "");
    }
    if (ret == ESP_OK) {
        ret = nvs_commit(handle);
    }

    nvs_close(handle);
    return ret;
}

esp_err_t settings_store_clear_wifi(void)
{
    nvs_handle_t handle;
    esp_err_t ret = nvs_open(SETTINGS_NAMESPACE, NVS_READWRITE, &handle);
    if (ret == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    if (ret != ESP_OK) {
        return ret;
    }

    esp_err_t ssid_ret = nvs_erase_key(handle, KEY_STA_SSID);
    esp_err_t pass_ret = nvs_erase_key(handle, KEY_STA_PASS);
    if (ssid_ret != ESP_OK && ssid_ret != ESP_ERR_NVS_NOT_FOUND) {
        ret = ssid_ret;
    } else if (pass_ret != ESP_OK && pass_ret != ESP_ERR_NVS_NOT_FOUND) {
        ret = pass_ret;
    } else {
        ret = nvs_commit(handle);
    }

    nvs_close(handle);
    return ret;
}
