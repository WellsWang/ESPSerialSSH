#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"

typedef enum {
    TERM_UART_PARITY_NONE = 0,
    TERM_UART_PARITY_EVEN,
    TERM_UART_PARITY_ODD,
} terminal_uart_parity_t;

typedef struct {
    int baud;
    uint8_t data_bits; /* 5, 6, 7 or 8 */
    terminal_uart_parity_t parity;
    uint8_t stop_bits; /* 1 or 2 */
    int tx_gpio;
    int rx_gpio;
} terminal_uart_config_t;

typedef struct {
    uint32_t rx_bytes;
    uint32_t tx_bytes;
    uint32_t rx_overflow;   /* bytes dropped because the RX ring was full */
    uint32_t tx_dropped;    /* bytes dropped because the TX ring stayed full */
    uint32_t frame_errors;
    uint32_t parity_errors;
    uint32_t break_events;
    uint32_t fifo_overflow; /* driver-level RX FIFO/ring overflow */
} terminal_uart_stats_t;

esp_err_t terminal_uart_init(const terminal_uart_config_t *config);
esp_err_t terminal_uart_set_config(const terminal_uart_config_t *config);
esp_err_t terminal_uart_set_loopback(bool enable);
void terminal_uart_flush(void);

size_t terminal_uart_write(const uint8_t *data, size_t len, TickType_t timeout);

/* Wait until the TX ring is empty and the UART has shifted out the last stop
 * bit (TX done). Returns false on timeout. */
bool terminal_uart_wait_tx_idle(TickType_t timeout);
size_t terminal_uart_read(uint8_t *data, size_t len, TickType_t timeout);

void terminal_uart_get_stats(terminal_uart_stats_t *out);
void terminal_uart_reset_stats(void);
