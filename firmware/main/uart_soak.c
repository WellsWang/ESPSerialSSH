#include "uart_soak.h"

#include <stdbool.h>
#include <stdint.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#define TAG "uart_soak"

#define SOAK_CHUNK           1024
#define SOAK_WRITE_MS        2000
#define SOAK_READ_MS         3000
#define SOAK_PROGRESS_US     (30LL * 1000 * 1000)
#define SOAK_MAX_TIMEOUTS    3

static uint32_t s_rng;

static uint32_t next_random(void)
{
    uint32_t x = s_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s_rng = x;
    return x;
}

static void fill_pattern(uint8_t *buffer, size_t len)
{
    size_t i = 0;
    while (i < len) {
        uint32_t value = next_random();
        for (int shift = 0; shift < 32 && i < len; shift += 8) {
            buffer[i++] = (uint8_t)(value >> shift);
        }
    }
}

static bool run_phase(const terminal_uart_config_t *base_config,
                      int baud,
                      uint32_t seconds)
{
    terminal_uart_config_t config = *base_config;
    config.baud = baud;
    config.data_bits = 8;
    config.parity = TERM_UART_PARITY_NONE;
    config.stop_bits = 1;

    esp_err_t err = terminal_uart_set_config(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%d 8N1: configuration failed: %s", baud, esp_err_to_name(err));
        return false;
    }
    terminal_uart_flush();
    terminal_uart_reset_stats();

    uint8_t tx[SOAK_CHUNK];
    uint8_t rx[SOAK_CHUNK];

    s_rng = 0x9E3779B9u ^ (uint32_t)baud;

    int64_t start_us = esp_timer_get_time();
    int64_t deadline_us = start_us + (int64_t)seconds * 1000000LL;
    int64_t next_progress_us = start_us + SOAK_PROGRESS_US;

    uint64_t sent_total = 0;
    uint64_t recv_total = 0;
    uint64_t mismatched = 0;
    uint32_t short_writes = 0;
    uint32_t short_reads = 0;
    uint32_t consecutive_timeouts = 0;
    int64_t first_mismatch = -1;

    ESP_LOGI(TAG, "phase start: %d 8N1 for %u s", baud, (unsigned)seconds);

    while (esp_timer_get_time() < deadline_us) {
        fill_pattern(tx, sizeof(tx));

        size_t sent = terminal_uart_write(tx, sizeof(tx), pdMS_TO_TICKS(SOAK_WRITE_MS));
        sent_total += sent;
        if (sent < sizeof(tx)) {
            short_writes++;
        }

        size_t received = terminal_uart_read(rx, sent, pdMS_TO_TICKS(SOAK_READ_MS));
        recv_total += received;
        if (received < sent) {
            short_reads++;
        }

        if (received == 0) {
            consecutive_timeouts++;
            if (consecutive_timeouts >= SOAK_MAX_TIMEOUTS) {
                ESP_LOGE(TAG, "%d 8N1: no data for %u chunks, aborting phase "
                         "(is the GPIO jumper still connected?)",
                         baud, (unsigned)SOAK_MAX_TIMEOUTS);
                break;
            }
        } else {
            consecutive_timeouts = 0;
        }

        size_t compare = (received < sent) ? received : sent;
        for (size_t i = 0; i < compare; i++) {
            if (rx[i] != tx[i]) {
                mismatched++;
                if (first_mismatch < 0) {
                    first_mismatch = (int64_t)(recv_total - received + i);
                }
            }
        }

        int64_t now_us = esp_timer_get_time();
        if (now_us >= next_progress_us) {
            next_progress_us = now_us + SOAK_PROGRESS_US;
            double elapsed_s = (double)(now_us - start_us) / 1000000.0;
            ESP_LOGI(TAG, "%d: %.0f/%u s, %llu B, %.0f B/s, mismatch=%llu, short=%u/%u",
                     baud, elapsed_s, (unsigned)seconds,
                     (unsigned long long)recv_total,
                     (elapsed_s > 0.0) ? (double)recv_total / elapsed_s : 0.0,
                     (unsigned long long)mismatched,
                     (unsigned)short_writes, (unsigned)short_reads);
        }
    }

    int64_t elapsed_us = esp_timer_get_time() - start_us;
    double elapsed_s = (double)elapsed_us / 1000000.0;

    terminal_uart_stats_t stats;
    terminal_uart_get_stats(&stats);

    bool ok = (mismatched == 0) &&
              (recv_total == sent_total) &&
              (sent_total > 0) &&
              (short_writes == 0) &&
              (short_reads == 0);

    ESP_LOGI(TAG, "phase %s: %d 8N1, %llu B in %.1f s (%.0f B/s), "
             "mismatch=%llu, short_wr=%u, short_rd=%u",
             ok ? "PASS" : "FAIL", baud,
             (unsigned long long)recv_total, elapsed_s,
             (elapsed_s > 0.0) ? (double)recv_total / elapsed_s : 0.0,
             (unsigned long long)mismatched,
             (unsigned)short_writes, (unsigned)short_reads);

    ESP_LOGI(TAG, "phase stats: rx_ovf=%u tx_drop=%u frame=%u parity=%u break=%u fifo=%u",
             (unsigned)stats.rx_overflow, (unsigned)stats.tx_dropped,
             (unsigned)stats.frame_errors, (unsigned)stats.parity_errors,
             (unsigned)stats.break_events, (unsigned)stats.fifo_overflow);

    if (first_mismatch >= 0) {
        ESP_LOGW(TAG, "first mismatch at byte offset %lld", (long long)first_mismatch);
    }

    return ok;
}

void uart_soak_run(const terminal_uart_config_t *base_config,
                   const int *bauds,
                   size_t bauds_count,
                   uint32_t seconds)
{
    ESP_LOGI(TAG, "sustained loopback soak: %u s per baud rate, %u phase(s)",
             (unsigned)seconds, (unsigned)bauds_count);

    bool all_ok = true;
    for (size_t i = 0; i < bauds_count; i++) {
        all_ok &= run_phase(base_config, bauds[i], seconds);
    }

    terminal_uart_set_config(base_config);
    terminal_uart_flush();

    ESP_LOGI(TAG, "soak %s", all_ok ? "PASSED" : "FAILED");
}
