#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "settings_store.h"

typedef struct {
    bool running;
    int bpm;
    int beats_per_measure;
    int beat_unit;
    int beat_index;
    bool sound_enabled;
    int led_enabled_mask;
    int beep_hz;
    int beep_ms;
    int current_led;
    bool moving_forward;
} metronome_state_t;

esp_err_t metronome_init(const app_settings_t *settings);
esp_err_t metronome_apply_settings(bool running, int bpm, int beats_per_measure, int beat_unit,
                                   bool sound_enabled, int led_enabled_mask,
                                   int beep_hz, int beep_ms);
esp_err_t metronome_set_running(bool running);
void metronome_get_state(metronome_state_t *state);
