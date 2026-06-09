#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "metronome_config.h"

esp_err_t led_control_init(void);
esp_err_t led_control_self_test(int hold_ms);
esp_err_t led_control_all_off(void);
esp_err_t led_control_show(int index);
esp_err_t led_control_set_enabled_mask(uint32_t enabled_mask);
const char *led_control_color_name(int index);
