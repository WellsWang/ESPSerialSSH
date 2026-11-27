#pragma once

#include <stdbool.h>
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

/*
 * Power-on hold detection: returns true only if the button stays pressed
 * (low) for the whole `ms` window. Returns immediately when the button is
 * released, so a normal boot is not delayed.
 */
bool board_button_is_held(int gpio, uint32_t ms);
