#include "buzzer.h"
#include "esp_log.h"
#include "led_control.h"
#include "metronome.h"
#include "settings_store.h"
#include "web_ui.h"
#include "wifi_apsta.h"

void app_main(void)
{
    static const char *TAG = "app";
    app_settings_t settings;

    ESP_ERROR_CHECK(settings_store_init());
    ESP_ERROR_CHECK(settings_store_load(&settings));

    ESP_ERROR_CHECK(led_control_init());
    ESP_ERROR_CHECK(led_control_self_test(700));
    ESP_ERROR_CHECK(buzzer_init());
    ESP_ERROR_CHECK(metronome_init(&settings));
    ESP_ERROR_CHECK(wifi_apsta_start(&settings));
    ESP_ERROR_CHECK(web_ui_start());

    ESP_LOGI(TAG, "Matronome ready. AP password: %s", METRONOME_SOFTAP_PASSWORD);
}
