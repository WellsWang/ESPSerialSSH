#pragma once

#include "esp_err.h"

/*
 * Status LED (on-board WS2812 or a single external addressable LED).
 *
 * States follow the application, not individual events:
 *   CONNECTING  blue slow blink  boot / Wi-Fi or SSH connecting
 *   READY       blue solid       network up, waiting for the shell
 *   SESSION     green solid      interactive shell running
 *   MENU        yellow solid     configuration menu on screen
 *   ERROR       red slow blink   连接/认证失败
 *   ACTIVITY    green quick flash (one shot, button feedback)
 *   OFF         disabled
 */
typedef enum {
    BOARD_LED_OFF = 0,
    BOARD_LED_CONNECTING,
    BOARD_LED_READY,
    BOARD_LED_SESSION,
    BOARD_LED_MENU,
    BOARD_LED_ERROR,
    BOARD_LED_ACTIVITY,
} board_led_state_t;

/* `gpio` < 0 disables the LED. */
esp_err_t board_led_init(int gpio);
void board_led_set_state(board_led_state_t state);