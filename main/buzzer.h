#pragma once

#include <stdbool.h>
#include "esp_err.h"

esp_err_t buzzer_init(void);
esp_err_t buzzer_beep(int frequency_hz, int duration_ms);
void buzzer_set_enabled(bool enabled);
void buzzer_stop(void);
