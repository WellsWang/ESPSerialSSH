#include "board_led.h"

#include <stdbool.h>
#include <stdint.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_strip.h"

#define TAG "board_led"

#define LED_TICK_MS        20
#define LED_ACTIVITY_MS    900
#define LED_BLINK_HALF_MS  500
#define LED_FLASH_HALF_MS  100

/* Keep the on-board LED dim; it is an indicator, not a lamp. */
#define LED_LEVEL          48

static led_strip_handle_t s_strip;
static bool s_ready;

static board_led_state_t s_state = BOARD_LED_OFF;
static board_led_state_t s_fallback = BOARD_LED_CONNECTING;
static int64_t s_state_start_ms;

static uint8_t s_last_r;
static uint8_t s_last_g;
static uint8_t s_last_b;
static bool s_last_valid;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void apply_color(uint8_t r, uint8_t g, uint8_t b)
{
    if (!s_ready) {
        return;
    }
    if (s_last_valid && r == s_last_r && g == s_last_g && b == s_last_b) {
        return;
    }

    s_last_r = r;
    s_last_g = g;
    s_last_b = b;
    s_last_valid = true;

    if (r == 0 && g == 0 && b == 0) {
        led_strip_clear(s_strip);
        return;
    }

    led_strip_set_pixel(s_strip, 0, r, g, b);
    led_strip_refresh(s_strip);
}

static void led_task(void *arg)
{
    (void)arg;

    while (true) {
        int64_t now = now_ms();
        int64_t elapsed = now - s_state_start_ms;

        if (s_state == BOARD_LED_ACTIVITY && elapsed >= LED_ACTIVITY_MS) {
            s_state = s_fallback;
            s_state_start_ms = now;
            elapsed = 0;
        }

        switch (s_state) {
        case BOARD_LED_CONNECTING: {
            bool on = ((elapsed / LED_BLINK_HALF_MS) & 1) == 0;
            apply_color(0, 0, on ? LED_LEVEL : 0);
            break;
        }
        case BOARD_LED_READY:
            apply_color(0, 0, LED_LEVEL);
            break;
        case BOARD_LED_SESSION:
            apply_color(0, LED_LEVEL, 0);
            break;
        case BOARD_LED_MENU:
            apply_color(LED_LEVEL, LED_LEVEL, 0);
            break;
        case BOARD_LED_ERROR: {
            bool on = ((elapsed / LED_BLINK_HALF_MS) & 1) == 0;
            apply_color(on ? LED_LEVEL : 0, 0, 0);
            break;
        }
        case BOARD_LED_ACTIVITY: {
            bool on = ((elapsed / LED_FLASH_HALF_MS) & 1) == 0;
            apply_color(0, on ? LED_LEVEL : 0, 0);
            break;
        }
        case BOARD_LED_OFF:
        default:
            apply_color(0, 0, 0);
            break;
        }

        vTaskDelay(pdMS_TO_TICKS(LED_TICK_MS));
    }
}

esp_err_t board_led_init(int gpio)
{
    if (gpio < 0) {
        ESP_LOGI(TAG, "status LED disabled by configuration");
        return ESP_OK;
    }

    led_strip_config_t strip_config = {
        .strip_gpio_num = gpio,
        .max_leds = 1,
    };
    led_strip_rmt_config_t rmt_config = {
        .resolution_hz = 10 * 1000 * 1000,
        .flags.with_dma = false,
    };

    esp_err_t err = led_strip_new_rmt_device(&strip_config, &rmt_config, &s_strip);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "led_strip init failed on GPIO%d: %s", gpio, esp_err_to_name(err));
        return err;
    }

    led_strip_clear(s_strip);
    s_ready = true;
    s_last_valid = false;

    /* Boot sweep: proves the data pin and each colour channel work. */
    static const uint8_t sweep[3][3] = {
        {LED_LEVEL, 0, 0},
        {0, LED_LEVEL, 0},
        {0, 0, LED_LEVEL},
    };
    for (int i = 0; i < 3; i++) {
        apply_color(sweep[i][0], sweep[i][1], sweep[i][2]);
        vTaskDelay(pdMS_TO_TICKS(400));
    }
    apply_color(0, 0, 0);
    vTaskDelay(pdMS_TO_TICKS(200));
    s_last_valid = false;

    s_state = BOARD_LED_CONNECTING;
    s_fallback = BOARD_LED_CONNECTING;
    s_state_start_ms = now_ms();

    BaseType_t ok = xTaskCreate(led_task, "led", 3072, NULL, 3, NULL);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "failed to start LED task");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "WS2812 status LED ready on GPIO%d", gpio);
    return ESP_OK;
}

void board_led_set_state(board_led_state_t state)
{
    if (state == s_state) {
        return; /* keep the blink phase stable when polled repeatedly */
    }

    if (state != BOARD_LED_ACTIVITY && state != BOARD_LED_MENU &&
        state != BOARD_LED_ERROR) {
        s_fallback = state;
    }

    s_state = state;
    s_state_start_ms = now_ms();
}