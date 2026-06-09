#include "led_control.h"

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static uint32_t s_enabled_mask = METRONOME_LED_ALL_ENABLED_MASK;

static int active_level(void)
{
    return METRONOME_LED_ACTIVE_HIGH ? 1 : 0;
}

static int inactive_level(void)
{
    return METRONOME_LED_ACTIVE_HIGH ? 0 : 1;
}

esp_err_t led_control_init(void)
{
    uint64_t pin_mask = 0;
    for (int i = 0; i < METRONOME_LED_COUNT; ++i) {
        pin_mask |= (1ULL << METRONOME_LED_GPIOS[i]);
    }

    gpio_config_t config = {
        .pin_bit_mask = pin_mask,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    esp_err_t ret = gpio_config(&config);
    if (ret != ESP_OK) {
        return ret;
    }
    return led_control_all_off();
}

esp_err_t led_control_all_off(void)
{
    esp_err_t ret = ESP_OK;
    for (int i = 0; i < METRONOME_LED_COUNT; ++i) {
        esp_err_t pin_ret = gpio_set_level(METRONOME_LED_GPIOS[i], inactive_level());
        if (pin_ret != ESP_OK) {
            ret = pin_ret;
        }
    }
    return ret;
}

esp_err_t led_control_self_test(int hold_ms)
{
    if (hold_ms < 20) {
        hold_ms = 20;
    }

    esp_err_t ret = ESP_OK;
    for (int i = 0; i < METRONOME_LED_COUNT; ++i) {
        esp_err_t pin_ret = led_control_show(i);
        if (pin_ret != ESP_OK) {
            ret = pin_ret;
        }
        vTaskDelay(pdMS_TO_TICKS(hold_ms));
    }

    esp_err_t off_ret = led_control_all_off();
    return ret != ESP_OK ? ret : off_ret;
}

esp_err_t led_control_show(int index)
{
    if (index < 0 || index >= METRONOME_LED_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t ret = ESP_OK;
    for (int i = 0; i < METRONOME_LED_COUNT; ++i) {
        bool enabled = (s_enabled_mask & (1U << i)) != 0;
        int level = (i == index && enabled) ? active_level() : inactive_level();
        esp_err_t pin_ret = gpio_set_level(METRONOME_LED_GPIOS[i], level);
        if (pin_ret != ESP_OK) {
            ret = pin_ret;
        }
    }
    return ret;
}

esp_err_t led_control_set_enabled_mask(uint32_t enabled_mask)
{
    s_enabled_mask = enabled_mask & METRONOME_LED_ALL_ENABLED_MASK;
    return led_control_all_off();
}

const char *led_control_color_name(int index)
{
    static const char *colors[METRONOME_LED_COUNT] = {
        "green",
        "red",
        "red",
        "yellow",
        "red",
        "red",
        "green",
    };

    if (index < 0 || index >= METRONOME_LED_COUNT) {
        return "off";
    }
    return colors[index];
}
