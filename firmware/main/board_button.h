#pragma once

#include <stdint.h>

#include "esp_err.h"

typedef enum {
    BOARD_BUTTON_SHORT_PRESS = 0,
    BOARD_BUTTON_LONG_PRESS,
} board_button_event_t;

typedef void (*board_button_callback_t)(board_button_event_t event, void *context);

/*
 * Initialise the configuration button on `gpio` (active low, internal pull-up)
 * and start the debounce task.
 */
esp_err_t board_button_init(int gpio, board_button_callback_t callback, void *context);
