#include "term_strap.h"

#include <stdio.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define TAG "term_strap"

static bool s_forced;
static bool s_strap_high;
static bool s_selected;

term_profile_id_t term_strap_select(void)
{
#if CONFIG_ESPSERIALSSH_TERM_PROFILE_FORCE_VT100
    s_forced = true;
    s_selected = true;
    ESP_LOGW(TAG, "terminal profile forced to VT100 (strap ignored)");
    return TERM_PROFILE_VT100;
#elif CONFIG_ESPSERIALSSH_TERM_PROFILE_FORCE_TV910
    s_forced = true;
    s_selected = true;
    ESP_LOGW(TAG, "terminal profile forced to TeleVideo 910 (strap ignored)");
    return TERM_PROFILE_TV910;
#else
    const int gpio = CONFIG_ESPSERIALSSH_TERM_PROFILE_GPIO;

    gpio_config_t io = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    esp_err_t err = gpio_config(&io);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GPIO%d setup failed (%s), defaulting to VT100", gpio,
                 esp_err_to_name(err));
        s_forced = true;
        s_selected = true;
        return TERM_PROFILE_VT100;
    }

    /* Let the pull-down settle after reset before sampling the jumper. */
    vTaskDelay(pdMS_TO_TICKS(10));
    int first = gpio_get_level(gpio);
    vTaskDelay(pdMS_TO_TICKS(5));
    int level = gpio_get_level(gpio);
    if (level != first) {
        ESP_LOGW(TAG, "GPIO%d changed while sampling (%d -> %d), using %d",
                 gpio, first, level, level);
    }

    s_forced = false;
    s_strap_high = level != 0;
    s_selected = true;

    term_profile_id_t id = term_profile_from_level(s_strap_high);
    ESP_LOGI(TAG, "strap GPIO%d = %s -> %s", gpio,
             s_strap_high ? "high" : "low", term_profile_get(id)->name);
    return id;
#endif
}

void term_strap_describe(char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return;
    }

    const term_profile_t *profile = term_profile_active();
    if (!s_selected) {
        snprintf(out, cap, "%s (default)", profile->name);
    } else if (s_forced) {
        snprintf(out, cap, "%s (forced)", profile->name);
    } else {
        snprintf(out, cap, "%s (strap %s)", profile->name,
                 s_strap_high ? "high" : "low");
    }
}
