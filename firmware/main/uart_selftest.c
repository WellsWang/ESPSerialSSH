#include "uart_selftest.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#define TAG "uart_selftest"

#define TEST_LEN        1024
#define TEST_WRITE_MS   2000
#define TEST_READ_MS    3000

static uint32_t s_random_state;

static uint32_t next_random(void)
{
    uint32_t x = s_random_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s_random_state = x;
    return x;
}

static void fill_pattern(uint8_t *buffer, size_t len, uint32_t seed, uint8_t mask)
{
    s_random_state = (seed != 0) ? seed : 1;
    for (size_t i = 0; i < len; i++) {
        buffer[i] = (uint8_t)(next_random() & mask);
    }
}

static bool run_case(const terminal_uart_config_t *base,
                     int baud,
                     uint8_t data_bits,
                     terminal_uart_parity_t parity,
                     uint8_t stop_bits,
                     uint8_t mask)
{
    uint8_t tx[TEST_LEN];
    uint8_t rx[TEST_LEN];

    terminal_uart_config_t config = *base;
    config.baud = baud;
    config.data_bits = data_bits;
    config.parity = parity;
    config.stop_bits = stop_bits;

    esp_err_t err = terminal_uart_set_config(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%d %u%c%u: configuration failed: %s",
                 baud, data_bits,
                 parity == TERM_UART_PARITY_NONE ? 'N'
                     : (parity == TERM_UART_PARITY_EVEN ? 'E' : 'O'),
                 stop_bits, esp_err_to_name(err));
        return false;
    }
    terminal_uart_flush();

    fill_pattern(tx, sizeof(tx), (uint32_t)baud ^ ((uint32_t)data_bits << 16), mask);

    int64_t start_us = esp_timer_get_time();
    size_t sent = terminal_uart_write(tx, sizeof(tx), pdMS_TO_TICKS(TEST_WRITE_MS));
    size_t received = terminal_uart_read(rx, sizeof(rx), pdMS_TO_TICKS(TEST_READ_MS));
    int64_t elapsed_us = esp_timer_get_time() - start_us;

    bool ok = (sent == sizeof(tx)) &&
              (received == sizeof(rx)) &&
              (memcmp(tx, rx, sizeof(tx)) == 0);

    uint32_t bytes_per_second = 0;
    if (elapsed_us > 0) {
        bytes_per_second = (uint32_t)(((uint64_t)received * 1000000ULL) /
                                      (uint64_t)elapsed_us);
    }

    ESP_LOGI(TAG, "%d %u%c%u: %s (sent %u, got %u, %u B/s, %lld ms)",
             baud, data_bits,
             parity == TERM_UART_PARITY_NONE ? 'N'
                 : (parity == TERM_UART_PARITY_EVEN ? 'E' : 'O'),
             stop_bits,
             ok ? "PASS" : "FAIL",
             (unsigned)sent, (unsigned)received,
             bytes_per_second,
             (long long)(elapsed_us / 1000));

    if (!ok) {
        ESP_LOGW(TAG, "check the GPIO%d-GPIO%d jumper", base->tx_gpio, base->rx_gpio);
    }
    return ok;
}

void uart_selftest_run(const terminal_uart_config_t *base_config)
{
    ESP_LOGI(TAG, "loopback self-test: GPIO%d (TX) -> GPIO%d (RX)",
             base_config->tx_gpio, base_config->rx_gpio);

    bool internal_loopback = false;
    bool all_ok = run_case(base_config, 9600, 8, TERM_UART_PARITY_NONE, 1, 0xFF);

    terminal_uart_stats_t stats;
    terminal_uart_get_stats(&stats);
    if (!all_ok && stats.rx_bytes == 0) {
        ESP_LOGW(TAG, "no external loopback data; switching to internal UART loopback");
        ESP_LOGW(TAG, "internal mode validates the driver only, not the GPIO pins");
        if (terminal_uart_set_loopback(true) != ESP_OK) {
            ESP_LOGE(TAG, "internal loopback unavailable; connect GPIO%d to GPIO%d and reset",
                     base_config->tx_gpio, base_config->rx_gpio);
            terminal_uart_set_config(base_config);
            terminal_uart_flush();
            return;
        }
        internal_loopback = true;
        terminal_uart_flush();
        terminal_uart_reset_stats();
        all_ok = run_case(base_config, 9600, 8, TERM_UART_PARITY_NONE, 1, 0xFF);
    }

    all_ok &= run_case(base_config, 19200, 8, TERM_UART_PARITY_NONE, 1, 0xFF);
    all_ok &= run_case(base_config, 38400, 8, TERM_UART_PARITY_NONE, 1, 0xFF);
    all_ok &= run_case(base_config, 57600, 8, TERM_UART_PARITY_NONE, 1, 0xFF);
    all_ok &= run_case(base_config, 115200, 8, TERM_UART_PARITY_NONE, 1, 0xFF);
    all_ok &= run_case(base_config, 9600, 7, TERM_UART_PARITY_EVEN, 1, 0x7F);

    if (internal_loopback) {
        terminal_uart_set_loopback(false);
    }

    /* Leave the port at the configured baseline. */
    terminal_uart_set_config(base_config);
    terminal_uart_flush();

    terminal_uart_get_stats(&stats);
    ESP_LOGI(TAG, "self-test %s (%s loopback); rx=%u tx=%u rx_ovf=%u tx_drop=%u frame=%u parity=%u break=%u fifo=%u",
             all_ok ? "PASSED" : "FAILED",
             internal_loopback ? "internal" : "external",
             stats.rx_bytes, stats.tx_bytes,
             stats.rx_overflow, stats.tx_dropped,
             stats.frame_errors, stats.parity_errors,
             stats.break_events, stats.fifo_overflow);
}
