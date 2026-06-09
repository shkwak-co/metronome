#include "metronome.h"

#include <string.h>
#include "buzzer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "led_control.h"
#include "metronome_config.h"

#define METRONOME_TASK_STACK 3072
#define METRONOME_TASK_PRIORITY 5

static SemaphoreHandle_t s_state_mutex;
static TaskHandle_t s_metronome_task;
static metronome_state_t s_state;
static bool s_initialized;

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

static void copy_state_locked(metronome_state_t *out)
{
    if (out != NULL) {
        memcpy(out, &s_state, sizeof(s_state));
    }
}

static void advance_led_locked(void)
{
    if (s_state.moving_forward) {
        if (s_state.current_led >= METRONOME_LED_COUNT - 1) {
            s_state.current_led = METRONOME_LED_COUNT - 2;
            s_state.moving_forward = false;
        } else {
            s_state.current_led++;
        }
    } else {
        if (s_state.current_led <= 0) {
            s_state.current_led = 1;
            s_state.moving_forward = true;
        } else {
            s_state.current_led--;
        }
    }

    if (s_state.current_led == 0 || s_state.current_led == METRONOME_LED_COUNT - 1) {
        s_state.beat_index = (s_state.beat_index + 1) % s_state.beats_per_measure;
    }
}

static void metronome_task(void *arg)
{
    (void)arg;
    bool was_stopped = true;

    while (true) {
        metronome_state_t snapshot;

        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        copy_state_locked(&snapshot);
        xSemaphoreGive(s_state_mutex);

        if (!snapshot.running) {
            if (!was_stopped) {
                (void)led_control_all_off();
                buzzer_stop();
                was_stopped = true;
            }
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        was_stopped = false;
        (void)led_control_show(snapshot.current_led);

        if (snapshot.sound_enabled &&
            (snapshot.current_led == 0 || snapshot.current_led == METRONOME_LED_COUNT - 1)) {
            int beep_hz = snapshot.beep_hz;
            if (snapshot.beat_index == 0) {
                beep_hz += METRONOME_ACCENT_BEEP_HZ_DELTA;
            }
            (void)buzzer_beep(beep_hz, snapshot.beep_ms);
        }

        int beat_ms = 60000 / clamp_int(snapshot.bpm, METRONOME_MIN_BPM, METRONOME_MAX_BPM);
        int frame_ms = beat_ms / (METRONOME_LED_COUNT - 1);
        if (frame_ms < 10) {
            frame_ms = 10;
        }

        vTaskDelay(pdMS_TO_TICKS(frame_ms));

        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        if (s_state.running) {
            advance_led_locked();
        }
        xSemaphoreGive(s_state_mutex);
    }
}

esp_err_t metronome_init(const app_settings_t *settings)
{
    if (s_initialized) {
        return ESP_OK;
    }

    s_state_mutex = xSemaphoreCreateMutex();
    if (s_state_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }

    s_state.running = false;
    s_state.bpm = settings != NULL ? settings->bpm : METRONOME_DEFAULT_BPM;
    s_state.beats_per_measure = settings != NULL ? settings->beats_per_measure :
                                                  METRONOME_DEFAULT_BEATS_PER_MEASURE;
    s_state.beat_unit = settings != NULL ? settings->beat_unit : METRONOME_DEFAULT_BEAT_UNIT;
    s_state.beat_index = 0;
    s_state.sound_enabled = settings != NULL ? settings->sound_enabled : true;
    s_state.led_enabled_mask = settings != NULL ? settings->led_enabled_mask :
                                                  METRONOME_LED_ALL_ENABLED_MASK;
    s_state.beep_hz = settings != NULL ? settings->beep_hz : METRONOME_DEFAULT_BEEP_HZ;
    s_state.beep_ms = settings != NULL ? settings->beep_ms : METRONOME_DEFAULT_BEEP_MS;
    s_state.current_led = 0;
    s_state.moving_forward = true;

    s_state.bpm = clamp_int(s_state.bpm, METRONOME_MIN_BPM, METRONOME_MAX_BPM);
    s_state.beats_per_measure = clamp_int(s_state.beats_per_measure,
                                          METRONOME_MIN_BEATS_PER_MEASURE,
                                          METRONOME_MAX_BEATS_PER_MEASURE);
    s_state.beat_unit = sanitize_beat_unit(s_state.beat_unit);
    s_state.led_enabled_mask &= METRONOME_LED_ALL_ENABLED_MASK;
    s_state.beep_hz = clamp_int(s_state.beep_hz, METRONOME_MIN_BEEP_HZ, METRONOME_MAX_BEEP_HZ);
    s_state.beep_ms = clamp_int(s_state.beep_ms, METRONOME_MIN_BEEP_MS, METRONOME_MAX_BEEP_MS);

    ESP_ERROR_CHECK(led_control_set_enabled_mask(s_state.led_enabled_mask));
    buzzer_set_enabled(s_state.sound_enabled);

    if (xTaskCreate(metronome_task, "metronome", METRONOME_TASK_STACK, NULL,
                    METRONOME_TASK_PRIORITY, &s_metronome_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    s_initialized = true;
    return ESP_OK;
}

esp_err_t metronome_apply_settings(bool running, int bpm, int beats_per_measure, int beat_unit,
                                   bool sound_enabled, int led_enabled_mask,
                                   int beep_hz, int beep_ms)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    bool was_running = s_state.running;
    int sanitized_beats_per_measure = clamp_int(beats_per_measure,
                                                METRONOME_MIN_BEATS_PER_MEASURE,
                                                METRONOME_MAX_BEATS_PER_MEASURE);
    int sanitized_beat_unit = sanitize_beat_unit(beat_unit);
    bool meter_changed = s_state.beats_per_measure != sanitized_beats_per_measure ||
                         s_state.beat_unit != sanitized_beat_unit;
    s_state.running = running;
    s_state.bpm = clamp_int(bpm, METRONOME_MIN_BPM, METRONOME_MAX_BPM);
    s_state.beats_per_measure = sanitized_beats_per_measure;
    s_state.beat_unit = sanitized_beat_unit;
    s_state.sound_enabled = sound_enabled;
    s_state.led_enabled_mask = led_enabled_mask & METRONOME_LED_ALL_ENABLED_MASK;
    s_state.beep_hz = clamp_int(beep_hz, METRONOME_MIN_BEEP_HZ, METRONOME_MAX_BEEP_HZ);
    s_state.beep_ms = clamp_int(beep_ms, METRONOME_MIN_BEEP_MS, METRONOME_MAX_BEEP_MS);
    if (!running || meter_changed) {
        s_state.beat_index = 0;
    }
    if (!running) {
        s_state.current_led = 0;
        s_state.moving_forward = true;
    } else if (!was_running) {
        s_state.current_led = 0;
        s_state.moving_forward = true;
    }
    xSemaphoreGive(s_state_mutex);

    (void)led_control_set_enabled_mask(led_enabled_mask);
    buzzer_set_enabled(sound_enabled);

    if (!running) {
        (void)led_control_all_off();
        buzzer_stop();
    }

    return ESP_OK;
}

esp_err_t metronome_set_running(bool running)
{
    metronome_state_t snapshot;
    metronome_get_state(&snapshot);
    return metronome_apply_settings(running, snapshot.bpm,
                                    snapshot.beats_per_measure, snapshot.beat_unit,
                                    snapshot.sound_enabled, snapshot.led_enabled_mask,
                                    snapshot.beep_hz, snapshot.beep_ms);
}

void metronome_get_state(metronome_state_t *state)
{
    if (state == NULL || s_state_mutex == NULL) {
        return;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    copy_state_locked(state);
    xSemaphoreGive(s_state_mutex);
}
