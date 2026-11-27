/*
 * ESPSerialSSH - P1 hardware bring-up
 *
 * UART1 is the terminal port. In self-test mode the firmware sends a
 * deterministic pattern and checks that it comes back (TX and RX GPIOs must be
 * connected with a jumper). With self-test disabled the firmware runs a simple
 * echo, which is the mode used with an external serial peer.
 */

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>

#include "board_button.h"
#include "board_led.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_psram.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "terminal_uart.h"
#include "uart_selftest.h"
#include "uart_soak.h"

static const char *TAG = "espserialssh";

static void log_board_info(void)
{
    ESP_LOGI(TAG, "ESPSerialSSH P1 bring-up");
    ESP_LOGI(TAG, "ESP-IDF: %s", esp_get_idf_version());

    esp_chip_info_t chip = {0};
    esp_chip_info(&chip);
    ESP_LOGI(TAG, "Chip: %s, %d core(s), rev v%d.%d",
             CONFIG_IDF_TARGET,
             chip.cores,
             chip.revision / 100,
             chip.revision % 100);

    uint32_t flash_size = 0;
    if (esp_flash_get_size(NULL, &flash_size) == ESP_OK) {
        ESP_LOGI(TAG, "Flash: %" PRIu32 " MB", flash_size / (1024U * 1024U));
    } else {
        ESP_LOGW(TAG, "Flash: size detection failed");
    }

#if CONFIG_SPIRAM
    ESP_LOGI(TAG, "PSRAM: %u KB total, %u KB free",
             (unsigned)(esp_psram_get_size() / 1024U),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024U));
#else
    ESP_LOGW(TAG, "PSRAM: not enabled in sdkconfig");
#endif

    ESP_LOGI(TAG, "Internal heap: %u KB free, %u KB minimum",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024U),
             (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024U));
}

static void log_uart_stats(void)
{
    terminal_uart_stats_t stats;
    terminal_uart_get_stats(&stats);
    ESP_LOGI(TAG, "UART1 stats: rx=%" PRIu32 " tx=%" PRIu32
             " rx_ovf=%" PRIu32 " tx_drop=%" PRIu32
             " frame=%" PRIu32 " parity=%" PRIu32
             " break=%" PRIu32 " fifo=%" PRIu32,
             stats.rx_bytes, stats.tx_bytes,
             stats.rx_overflow, stats.tx_dropped,
             stats.frame_errors, stats.parity_errors,
             stats.break_events, stats.fifo_overflow);
}

static void button_callback(board_button_event_t event, void *context)
{
    (void)context;
    if (event == BOARD_BUTTON_SHORT_PRESS) {
        ESP_LOGI(TAG, "button: short press");
        board_led_set_state(BOARD_LED_ACTIVITY);
        log_uart_stats();
    } else {
        ESP_LOGW(TAG, "button: long press (factory reset arrives in P8)");
        board_led_set_state(BOARD_LED_ERROR);
    }
}

#if !CONFIG_ESPSERIALSSH_UART_SELFTEST
static void echo_task(void *arg)
{
    (void)arg;
    uint8_t buffer[256];

    while (true) {
        size_t received = terminal_uart_read(buffer, sizeof(buffer), pdMS_TO_TICKS(100));
        if (received == 0) {
            continue;
        }
        size_t sent = terminal_uart_write(buffer, received, pdMS_TO_TICKS(1000));
        if (sent < received) {
            ESP_LOGW(TAG, "echo: dropped %u byte(s)", (unsigned)(received - sent));
        }
    }
}
#endif

void app_main(void)
{
    log_board_info();

    terminal_uart_config_t config = {
        .baud = CONFIG_ESPSERIALSSH_UART_BAUD,
        .data_bits = 8,
        .parity = TERM_UART_PARITY_NONE,
        .stop_bits = 1,
        .tx_gpio = CONFIG_ESPSERIALSSH_UART_TX_GPIO,
        .rx_gpio = CONFIG_ESPSERIALSSH_UART_RX_GPIO,
    };

    ESP_ERROR_CHECK(terminal_uart_init(&config));

    esp_err_t led_err = board_led_init(CONFIG_ESPSERIALSSH_LED_GPIO);
    if (led_err != ESP_OK) {
        ESP_LOGW(TAG, "status LED unavailable: %s", esp_err_to_name(led_err));
    }

    ESP_ERROR_CHECK(board_button_init(CONFIG_ESPSERIALSSH_BUTTON_GPIO,
                                      button_callback, NULL));

    if (board_button_is_held(CONFIG_ESPSERIALSSH_BUTTON_GPIO, 2000)) {
        ESP_LOGW(TAG, "button held at boot: menu request (menu arrives in P3)");
        board_led_set_state(BOARD_LED_MENU);
        vTaskDelay(pdMS_TO_TICKS(2000));
        board_led_set_state(BOARD_LED_IDLE);
    }

#if CONFIG_ESPSERIALSSH_UART_SOAK
    static const int soak_bauds[] = {9600, 115200};
    uart_soak_run(&config, soak_bauds,
                  sizeof(soak_bauds) / sizeof(soak_bauds[0]),
                  CONFIG_ESPSERIALSSH_SOAK_SECONDS);
    ESP_LOGI(TAG, "soak finished; heartbeat every 30 s");
#elif CONFIG_ESPSERIALSSH_UART_SELFTEST
    uart_selftest_run(&config);
    ESP_LOGI(TAG, "self-test finished; heartbeat every 30 s");
#else
    BaseType_t ok = xTaskCreate(echo_task, "uart_echo", 4096, NULL, 9, NULL);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "failed to start echo task");
    }
    ESP_LOGI(TAG, "echo mode: UART1 bytes are sent back");
#endif

    uint32_t tick = 0;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(30000));
        tick++;
        ESP_LOGI(TAG, "heartbeat %" PRIu32 ", uptime %" PRIu32 " s",
                 tick, (uint32_t)(esp_timer_get_time() / 1000000));
        log_uart_stats();
    }
}
