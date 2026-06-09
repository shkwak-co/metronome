#include "buzzer.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "metronome_config.h"

#if METRONOME_BUZZER_PASSIVE_PWM
#include "driver/ledc.h"
#else
#include "driver/gpio.h"
#endif

#define BUZZER_TASK_STACK 2048
#define BUZZER_TASK_PRIORITY 6

#if METRONOME_BUZZER_PASSIVE_PWM
#define BUZZER_LEDC_MODE LEDC_LOW_SPEED_MODE
#define BUZZER_LEDC_TIMER LEDC_TIMER_0
#define BUZZER_LEDC_CHANNEL LEDC_CHANNEL_0
#define BUZZER_LEDC_DUTY_RES LEDC_TIMER_10_BIT
#define BUZZER_LEDC_DUTY_ON 512
#endif

typedef struct {
    int frequency_hz;
    int duration_ms;
} buzzer_request_t;

static QueueHandle_t s_buzzer_queue;
static TaskHandle_t s_buzzer_task;
static bool s_initialized;
static volatile bool s_enabled = true;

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

static void buzzer_on(int frequency_hz)
{
#if METRONOME_BUZZER_PASSIVE_PWM
    (void)ledc_set_freq(BUZZER_LEDC_MODE, BUZZER_LEDC_TIMER, frequency_hz);
    (void)ledc_set_duty(BUZZER_LEDC_MODE, BUZZER_LEDC_CHANNEL, BUZZER_LEDC_DUTY_ON);
    (void)ledc_update_duty(BUZZER_LEDC_MODE, BUZZER_LEDC_CHANNEL);
#else
    (void)gpio_set_level(METRONOME_BUZZER_GPIO, METRONOME_BUZZER_ACTIVE_HIGH ? 1 : 0);
#endif
}

void buzzer_stop(void)
{
#if METRONOME_BUZZER_PASSIVE_PWM
    (void)ledc_set_duty(BUZZER_LEDC_MODE, BUZZER_LEDC_CHANNEL, 0);
    (void)ledc_update_duty(BUZZER_LEDC_MODE, BUZZER_LEDC_CHANNEL);
#else
    (void)gpio_set_level(METRONOME_BUZZER_GPIO, METRONOME_BUZZER_ACTIVE_HIGH ? 0 : 1);
#endif
}

static void buzzer_task(void *arg)
{
    (void)arg;
    buzzer_request_t request;

    while (true) {
        if (xQueueReceive(s_buzzer_queue, &request, portMAX_DELAY) == pdTRUE) {
            request.frequency_hz = clamp_int(request.frequency_hz,
                                             METRONOME_MIN_BEEP_HZ,
                                             METRONOME_MAX_BEEP_HZ);
            request.duration_ms = clamp_int(request.duration_ms,
                                            METRONOME_MIN_BEEP_MS,
                                            METRONOME_MAX_BEEP_MS);
            if (s_enabled) {
                buzzer_on(request.frequency_hz);
                vTaskDelay(pdMS_TO_TICKS(request.duration_ms));
                buzzer_stop();
            }
        }
    }
}

esp_err_t buzzer_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

#if METRONOME_BUZZER_PASSIVE_PWM
    ledc_timer_config_t timer_config = {
        .speed_mode = BUZZER_LEDC_MODE,
        .duty_resolution = BUZZER_LEDC_DUTY_RES,
        .timer_num = BUZZER_LEDC_TIMER,
        .freq_hz = METRONOME_DEFAULT_BEEP_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    esp_err_t ret = ledc_timer_config(&timer_config);
    if (ret != ESP_OK) {
        return ret;
    }

    ledc_channel_config_t channel_config = {
        .gpio_num = METRONOME_BUZZER_GPIO,
        .speed_mode = BUZZER_LEDC_MODE,
        .channel = BUZZER_LEDC_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = BUZZER_LEDC_TIMER,
        .duty = 0,
        .hpoint = 0,
        .sleep_mode = LEDC_SLEEP_MODE_NO_ALIVE_NO_PD,
    };
    ret = ledc_channel_config(&channel_config);
    if (ret != ESP_OK) {
        return ret;
    }
#else
    gpio_config_t config = {
        .pin_bit_mask = 1ULL << METRONOME_BUZZER_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t ret = gpio_config(&config);
    if (ret != ESP_OK) {
        return ret;
    }
    buzzer_stop();
#endif

    s_buzzer_queue = xQueueCreate(1, sizeof(buzzer_request_t));
    if (s_buzzer_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }

    if (xTaskCreate(buzzer_task, "buzzer", BUZZER_TASK_STACK, NULL,
                    BUZZER_TASK_PRIORITY, &s_buzzer_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    s_initialized = true;
    return ESP_OK;
}

esp_err_t buzzer_beep(int frequency_hz, int duration_ms)
{
    if (!s_initialized || s_buzzer_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_enabled) {
        return ESP_OK;
    }

    buzzer_request_t request = {
        .frequency_hz = frequency_hz,
        .duration_ms = duration_ms,
    };
    xQueueOverwrite(s_buzzer_queue, &request);
    return ESP_OK;
}

void buzzer_set_enabled(bool enabled)
{
    s_enabled = enabled;
    if (!enabled) {
        if (s_buzzer_queue != NULL) {
            xQueueReset(s_buzzer_queue);
        }
        buzzer_stop();
    }
}
