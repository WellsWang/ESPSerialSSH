#pragma once

#include "esp_err.h"

/*
 * Status LED (on-board WS2812 or a single external addressable LED).
 *
 * P1 behaviour:
 *   BOARD_LED_IDLE      blue slow blink (running, no session)
 *   BOARD_LED_ACTIVITY  green quick flashes (short press recognised)
 *   BOARD_LED_MENU      yellow solid (power-on hold / menu request)
 *   BOARD_LED_ERROR     red fast blink (long press recognised)
 *   BOARD_LED_OFF       LED disabled
 */
typedef enum {
    BOARD_LED_OFF = 0,
    BOARD_LED_IDLE,
    BOARD_LED_ACTIVITY,
    BOARD_LED_MENU,
    BOARD_LED_ERROR,
} board_led_state_t;

/* `gpio` < 0 disables the LED. */
esp_err_t board_led_init(int gpio);
void board_led_set_state(board_led_state_t state);
