#include "board_button.h"

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TAG "board_button"

#define BUTTON_POLL_MS     10
#define BUTTON_DEBOUNCE_MS 30
#define BUTTON_SHORT_MIN_MS 50
#define BUTTON_SHORT_MAX_MS 1000
#define BUTTON_LONG_MS     10000

static board_button_callback_t s_callback;
static void *s_context;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void button_task(void *arg)
{
    int gpio = (int)(intptr_t)arg;

    bool stable = gpio_get_level(gpio) != 0; /* true = released */
    bool last_raw = stable;
    int64_t last_change_ms = now_ms();
    int64_t press_start_ms = 0;
    bool long_fired = false;

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));

        bool raw = gpio_get_level(gpio) != 0;
        int64_t now = now_ms();

        if (raw != last_raw) {
            last_raw = raw;
            last_change_ms = now;
        }

        if (raw != stable && (now - last_change_ms) >= BUTTON_DEBOUNCE_MS) {
            stable = raw;
            if (!stable) {
                press_start_ms = now;
                long_fired = false;
                ESP_LOGD(TAG, "pressed");
            } else {
                int64_t held_ms = now - press_start_ms;
                ESP_LOGD(TAG, "released after %lld ms", (long long)held_ms);
                if (held_ms >= BUTTON_SHORT_MIN_MS && held_ms <= BUTTON_SHORT_MAX_MS) {
                    if (s_callback != NULL) {
                        s_callback(BOARD_BUTTON_SHORT_PRESS, s_context);
                    }
                }
            }
        }

        if (!stable && !long_fired && (now - press_start_ms) >= BUTTON_LONG_MS) {
            long_fired = true;
            ESP_LOGW(TAG, "long press detected");
            if (s_callback != NULL) {
                s_callback(BOARD_BUTTON_LONG_PRESS, s_context);
            }
        }
    }
}

esp_err_t board_button_init(int gpio, board_button_callback_t callback, void *context)
{
    if (gpio < 0) {
        return ESP_ERR_INVALID_ARG;
    }

    s_callback = callback;
    s_context = context;

    gpio_config_t io = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    esp_err_t err = gpio_config(&io);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "gpio_config(GPIO%d) failed: %s", gpio, esp_err_to_name(err));
        return err;
    }

    BaseType_t ok = xTaskCreate(button_task, "button", 3072, (void *)(intptr_t)gpio,
                                5, NULL);
    if (ok != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "button ready on GPIO%d (active low)", gpio);
    return ESP_OK;
}

bool board_button_is_held(int gpio, uint32_t ms)
{
    if (gpio < 0 || gpio_get_level(gpio) != 0) {
        return false;
    }

    int64_t start = now_ms();
    while ((now_ms() - start) < (int64_t)ms) {
        if (gpio_get_level(gpio) != 0) {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));
    }
    return true;
}
