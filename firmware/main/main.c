/*
 * ESPSerialSSH - P0 skeleton
 *
 * Goal: prove that the ESP-IDF toolchain, the N16R8 board configuration
 * (16 MB flash + 8 MB octal PSRAM) and the libssh2 component all build and
 * run before any application logic is added.
 */

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>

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

static const char *TAG = "espserialssh";

static void log_board_info(void)
{
    ESP_LOGI(TAG, "ESPSerialSSH P0 boot");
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

void app_main(void)
{
    log_board_info();

    ESP_LOGI(TAG, "P0 hello world running; heartbeat every 5 s");

    uint32_t tick = 0;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        tick++;
        ESP_LOGI(TAG, "heartbeat %" PRIu32 ", uptime %" PRIu32 " s",
                 tick,
                 (uint32_t)(esp_timer_get_time() / 1000000));
    }
}
