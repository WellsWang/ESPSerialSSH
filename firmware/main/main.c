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
#include "config.h"
#include "config_store.h"
#include "logbuf.h"
#include "menu.h"
#include "ssh_client.h"
#include "ssh_selftest.h"
#include "ssh_session.h"
#include "ssh_client.h"
#include "ssh_util.h"
#include "vt100.h"
#include "wifi_manager.h"
#include "wifi_util.h"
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
#include "term_input.h"
#include "term_probe.h"
#include "term_strap.h"
#include "uart_selftest.h"
#include "uart_soak.h"

static const char *TAG = "espserialssh";

static const char *reset_reason_text(esp_reset_reason_t reason)
{
    switch (reason) {
    case ESP_RST_POWERON:   return "power-on";
    case ESP_RST_EXT:       return "external pin";
    case ESP_RST_SW:        return "software restart";
    case ESP_RST_PANIC:     return "panic";
    case ESP_RST_INT_WDT:   return "interrupt watchdog";
    case ESP_RST_TASK_WDT:  return "task watchdog";
    case ESP_RST_WDT:       return "other watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep wake";
    case ESP_RST_BROWNOUT:  return "brownout";
    case ESP_RST_SDIO:      return "sdio";
    default:                return "unknown";
    }
}

static terminal_uart_config_t uart_config_from(const app_config_t *cfg)
{
    terminal_uart_config_t uart = {
        .baud = (int)cfg->serial.baud,
        .data_bits = cfg->serial.data_bits,
        .parity = TERM_UART_PARITY_NONE,
        .stop_bits = cfg->serial.stop_bits,
        .tx_gpio = CONFIG_ESPSERIALSSH_UART_TX_GPIO,
        .rx_gpio = CONFIG_ESPSERIALSSH_UART_RX_GPIO,
    };

    if (cfg->serial.parity == CFG_PARITY_EVEN) {
        uart.parity = TERM_UART_PARITY_EVEN;
    } else if (cfg->serial.parity == CFG_PARITY_ODD) {
        uart.parity = TERM_UART_PARITY_ODD;
    }
    return uart;
}

static void load_configuration(app_config_t *cfg, bool *configured)
{
    esp_err_t err = config_store_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS unavailable (%s), using defaults", esp_err_to_name(err));
        config_set_defaults(cfg);
        *configured = false;
        return;
    }

    err = config_store_load(cfg, configured, NULL);
    if (err == ESP_ERR_NOT_FOUND) {
        ESP_LOGW(TAG, "no saved configuration yet; defaults are in use");
    } else if (err != ESP_OK) {
        ESP_LOGE(TAG, "configuration load failed: %s", esp_err_to_name(err));
    }

    char summary[320];
    config_describe(cfg, summary, sizeof(summary));
    ESP_LOGI(TAG, "config: %s", summary);
    ESP_LOGI(TAG, "config: slot=%c configured=%d schema=%u",
             config_store_last_slot(), *configured ? 1 : 0,
             (unsigned)cfg->system.config_version);
}

static void log_board_info(void)
{
    ESP_LOGI(TAG, "ESPSerialSSH bring-up");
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
#if CONFIG_ESPSERIALSSH_UART_MENU || CONFIG_ESPSERIALSSH_APP
        menu_request_open();
#endif
    } else {
        ESP_LOGW(TAG, "button: long press -> factory reset confirmation");
#if CONFIG_ESPSERIALSSH_UART_MENU || CONFIG_ESPSERIALSSH_APP
        menu_request_factory_reset();
#endif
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

#if CONFIG_ESPSERIALSSH_WIFI_SOAK
/* P4-T06/T12: drop the link on purpose and measure the automatic recovery. */
static bool wifi_wait_state(wifi_state_t wanted, uint32_t timeout_ms,
                            wifi_status_t *out)
{
    uint32_t waited = 0;
    wifi_status_t status;
    while (waited <= timeout_ms) {
        wifi_manager_get_status(&status);
        if (status.state == wanted) {
            if (out != NULL) {
                *out = status;
            }
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(250));
        waited += 250;
    }
    if (out != NULL) {
        *out = status;
    }
    return false;
}

static void wifi_soak_task(void *arg)
{
    const app_config_t *cfg = (const app_config_t *)arg;
    int failures = 0;
    wifi_status_t status;

    for (int cycle = 1; cycle <= CONFIG_ESPSERIALSSH_WIFI_SOAK_CYCLES; cycle++) {
        if (!wifi_wait_state(WIFI_STATE_CONNECTED, 60000, &status)) {
            ESP_LOGE(TAG, "wifi soak %d: never connected (%s)", cycle,
                     status.last_error);
            failures++;
            continue;
        }
        ESP_LOGI(TAG, "wifi soak %d: connected, ip %s, rssi %d", cycle,
                 status.ip, status.rssi);

        wifi_manager_disconnect();
        ESP_LOGW(TAG, "wifi soak %d: link dropped on purpose", cycle);

        int64_t start = esp_timer_get_time();
        if (wifi_wait_state(WIFI_STATE_CONNECTED, 90000, &status)) {
            ESP_LOGI(TAG, "wifi soak %d: recovered in %.1f s, ip %s, attempts %u",
                     cycle, (double)(esp_timer_get_time() - start) / 1000000.0,
                     status.ip, (unsigned)status.attempt);
        } else {
            ESP_LOGE(TAG, "wifi soak %d: no recovery within 90 s (%s)", cycle,
                     status.last_error);
            failures++;
        }
    }

    ESP_LOGI(TAG, "wifi soak %s (%d cycle(s), %d failure(s))",
             failures == 0 ? "PASSED" : "FAILED",
             CONFIG_ESPSERIALSSH_WIFI_SOAK_CYCLES, failures);

#if CONFIG_ESPSERIALSSH_WIFI_BAD_PASSWORD_TEST
    if (cfg->wifi.password[0] != '\0') {
        app_config_t bad = *cfg;
        bad.wifi.password[0] = (bad.wifi.password[0] == 'z') ? 'y' : 'z';

        ESP_LOGW(TAG, "bad-password test: applying a corrupted password");
        wifi_manager_apply(&bad);
        bool failed = wifi_wait_state(WIFI_STATE_FAILED, 40000, &status);
        ESP_LOGI(TAG, "bad-password test: state %s, error \"%s\" -> %s",
                 wifi_state_name(status.state), status.last_error,
                 (failed && status.last_error[0] != '\0') ? "PASS" : "FAIL");

        ESP_LOGI(TAG, "bad-password test: restoring the saved credentials");
        wifi_manager_apply(cfg);
        bool back = wifi_wait_state(WIFI_STATE_CONNECTED, 40000, &status);
        ESP_LOGI(TAG, "bad-password test: restored -> %s", back ? "PASS" : "FAIL");
    } else {
        ESP_LOGW(TAG, "bad-password test skipped: the network is open");
    }
#endif

    vTaskDelete(NULL);
}
#endif

static void rescue_sweep(const terminal_uart_config_t *base)
{
    static const int rates[] = { 9600, 19200, 38400, 57600, 115200 };

    for (int i = 0; i < (int)(sizeof(rates) / sizeof(rates[0])); i++) {
        terminal_uart_config_t sweep = *base;
        sweep.baud = rates[i];
        if (terminal_uart_set_config(&sweep) == ESP_OK) {
            char profile[64];
            term_strap_describe(profile, sizeof(profile));
            char message[224];
            int len = snprintf(message, sizeof(message),
                               "\r\n*** ESPSerialSSH rescue mode ***\r\n"
                               "This frame is %d 8N1.\r\n"
                               "Terminal profile: %s.\r\n"
                               "Configured terminal rate: %d.\r\n"
                               "Set your terminal to %d, then press the button "
                               "for the menu.\r\n",
                               rates[i], profile, base->baud, base->baud);
            terminal_uart_write((const uint8_t *)message, (size_t)len,
                                pdMS_TO_TICKS(500));
        }
        vTaskDelay(pdMS_TO_TICKS(1200));
    }

    terminal_uart_set_config(base);
    ESP_LOGW(TAG, "rescue sweep finished, back to %d 8N1", base->baud);
}

void app_main(void)
{
    logbuf_init();
    log_board_info();
    ESP_LOGI(TAG, "reset reason: %s",
             reset_reason_text(esp_reset_reason()));

    term_profile_id_t profile_id = term_strap_select();
    term_profile_set_active(term_profile_get(profile_id));
    ESP_LOGI(TAG, "terminal profile: %s", term_profile_active()->name);

    static app_config_t cfg; /* the menu task keeps a pointer to it */
    bool configured = false;
    load_configuration(&cfg, &configured);
    log_set_level((int)cfg.system.log_level);

    terminal_uart_config_t config = uart_config_from(&cfg);

    ESP_ERROR_CHECK(terminal_uart_init(&config));

#if CONFIG_ESPSERIALSSH_TERM_PROBE
    ESP_LOGI(TAG, "terminal probe: painting patterns for %s",
             term_profile_active()->name);
    term_probe_run(term_profile_active());
    /* term_probe_run never returns */
#endif

    esp_err_t led_err = board_led_init(cfg.system.led_enabled
                                           ? CONFIG_ESPSERIALSSH_LED_GPIO
                                           : -1);
    if (led_err != ESP_OK) {
        ESP_LOGW(TAG, "status LED unavailable: %s", esp_err_to_name(led_err));
    }

    ESP_ERROR_CHECK(board_button_init(CONFIG_ESPSERIALSSH_BUTTON_GPIO,
                                      button_callback, NULL));

    if (board_button_is_held(CONFIG_ESPSERIALSSH_BUTTON_GPIO, 2000)) {
        ESP_LOGW(TAG, "button held at boot: rescue sweep + menu");
        board_led_set_state(BOARD_LED_MENU);
        rescue_sweep(&config);
#if CONFIG_ESPSERIALSSH_UART_MENU || CONFIG_ESPSERIALSSH_APP
        menu_request_open();
#endif
        vTaskDelay(pdMS_TO_TICKS(500));
        board_led_set_state(BOARD_LED_CONNECTING);
    }

#if CONFIG_ESPSERIALSSH_WDT_SELFTEST
    if (esp_reset_reason() != ESP_RST_TASK_WDT) {
        ESP_LOGW(TAG, "WDT self-test: starving the idle task now");
        vTaskDelay(pdMS_TO_TICKS(300));
        while (true) {
            /* Busy loop with no yield: the task watchdog must reboot us. */
        }
    }
    ESP_LOGI(TAG, "WDT self-test: previous boot was a task watchdog reset: PASS");
#endif

#if CONFIG_ESPSERIALSSH_WIFI
    esp_err_t wifi_err = wifi_manager_init();
    if (wifi_err == ESP_OK) {
        wifi_manager_apply(&cfg);
#if CONFIG_ESPSERIALSSH_WIFI_SOAK
        xTaskCreate(wifi_soak_task, "wifi_soak", 4096, &cfg, 5, NULL);
#endif
    } else {
        ESP_LOGE(TAG, "Wi-Fi unavailable: %s", esp_err_to_name(wifi_err));
    }
#endif

    ssh_client_init();

#if CONFIG_ESPSERIALSSH_SSH_SELFTEST
    ssh_selftest_start(&cfg);
#endif

#if CONFIG_ESPSERIALSSH_CONFIG_SELFTEST
    int failures = config_test_run();
    ESP_LOGI(TAG, "config self-test: %d failure(s)", failures);
#endif

#if CONFIG_ESPSERIALSSH_MENU_SELFTEST
    int menu_failures = menu_test_run();
    int wifi_failures = wifi_test_run();
    int vt100_failures = vt100_test_run();
    int ssh_failures = ssh_test_run();
    int term_failures = term_profile_test_run();
    int term_input_failures = term_input_test_run();
    ESP_LOGI(TAG,
             "self-test: menu %d, wifi %d, vt100 %d, ssh %d, term %d, "
             "term_input %d failure(s)",
             menu_failures, wifi_failures, vt100_failures, ssh_failures,
             term_failures, term_input_failures);
#endif

#if CONFIG_ESPSERIALSSH_UART_SOAK
    static const int soak_bauds[] = {9600, 115200};
    uart_soak_run(&config, soak_bauds,
                  sizeof(soak_bauds) / sizeof(soak_bauds[0]),
                  CONFIG_ESPSERIALSSH_SOAK_SECONDS);
    ESP_LOGI(TAG, "soak finished; heartbeat every 30 s");
#elif CONFIG_ESPSERIALSSH_UART_SELFTEST
    uart_selftest_run(&config);
    ESP_LOGI(TAG, "self-test finished; heartbeat every 30 s");
#elif CONFIG_ESPSERIALSSH_UART_MENU
    menu_start(&cfg);
    ESP_LOGI(TAG, "menu mode: short press the button to reopen the menu");
#elif CONFIG_ESPSERIALSSH_SESSION
    ssh_session_start(&cfg);
    ESP_LOGI(TAG, "session mode: UART1 is bridged to the SSH shell");
#elif CONFIG_ESPSERIALSSH_APP
    ssh_session_start(&cfg);
    menu_start(&cfg);
    ESP_LOGI(TAG, "app mode: shell on the terminal, menu on the button");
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
