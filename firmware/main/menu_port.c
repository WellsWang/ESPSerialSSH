/*
 * Menu glue: UART1 key input, full-screen ANSI output, NVS callbacks and the
 * button integration. The pure menu logic lives in menu.c.
 */

#include "menu.h"

#include <stdio.h>
#include <string.h>

#include "board_led.h"
#include "board_button.h"
#include "config_store.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "terminal_uart.h"

#define TAG "menu_port"

#define ANSI_BUF_SIZE 16384

static menu_t s_menu;
static menu_screen_t s_screen;
static char s_ansi[ANSI_BUF_SIZE];

static app_config_t *s_live_config;
static volatile bool s_open_request;
static volatile bool s_open;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void menu_request_open(void)
{
    s_open_request = true;
}

bool menu_is_open(void)
{
    return s_open;
}

/* -------------------------------------------------------------------------- */
/* Key decoding                                                               */
/* -------------------------------------------------------------------------- */

static int read_key(uint32_t timeout_ms)
{
    uint8_t ch;
    if (terminal_uart_read(&ch, 1, pdMS_TO_TICKS(timeout_ms)) == 0) {
        return MENU_KEY_NONE;
    }

    switch (ch) {
    case 0x1B: {
        uint8_t first;
        if (terminal_uart_read(&first, 1, pdMS_TO_TICKS(40)) == 0) {
            return MENU_KEY_ESC;
        }
        if (first != '[' && first != 'O') {
            return MENU_KEY_ESC;
        }
        uint8_t second;
        if (terminal_uart_read(&second, 1, pdMS_TO_TICKS(40)) == 0) {
            return MENU_KEY_ESC;
        }
        switch (second) {
        case 'A':
            return MENU_KEY_UP;
        case 'B':
            return MENU_KEY_DOWN;
        case 'C':
            return MENU_KEY_RIGHT;
        case 'D':
            return MENU_KEY_LEFT;
        default:
            return MENU_KEY_NONE;
        }
    }
    case '\r':
    case '\n':
        return MENU_KEY_ENTER;
    case 0x7F:
    case 0x08:
        return MENU_KEY_BACKSPACE;
    default:
        return (ch >= 0x20 && ch < 0x7F) ? ch : MENU_KEY_NONE;
    }
}

/* -------------------------------------------------------------------------- */
/* Callbacks                                                                  */
/* -------------------------------------------------------------------------- */

static bool save_cb(const app_config_t *cfg, void *ctx)
{
    (void)ctx;
    return config_store_save(cfg) == ESP_OK;
}

static bool reset_cb(void *ctx)
{
    (void)ctx;
    return config_store_factory_reset() == ESP_OK;
}

static bool reboot_cb(void *ctx)
{
    (void)ctx;
    ESP_LOGW(TAG, "reboot requested from the menu");
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
    return true;
}

/* -------------------------------------------------------------------------- */
/* Rendering                                                                  */
/* -------------------------------------------------------------------------- */

static void fill_diagnostics(menu_t *menu)
{
    menu->diag.uptime_s = now_ms() / 1000u;
    /* Internal RAM only: the general heap includes PSRAM, which would hide the
     * real headroom. */
    menu->diag.free_heap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    menu->diag.min_heap = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    menu->diag.psram_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);

    terminal_uart_stats_t stats;
    terminal_uart_get_stats(&stats);
    menu->diag.rx_bytes = stats.rx_bytes;
    menu->diag.tx_bytes = stats.tx_bytes;
    menu->diag.rx_overflow = stats.rx_overflow;

    menu->diag.slot = config_store_last_slot();
    menu->diag.configured = config_is_configured(&menu->saved);
    snprintf(menu->diag.version, sizeof(menu->diag.version), "P3 / IDF %s",
             esp_get_idf_version());
}

static void draw(const menu_t *menu)
{
    menu_render(menu, &s_screen);

    size_t written = 0;
    if (!menu_screen_to_ansi(&s_screen, s_ansi, sizeof(s_ansi), &written)) {
        ESP_LOGE(TAG, "screen does not fit the %u byte output buffer",
                 (unsigned)sizeof(s_ansi));
        return;
    }

    size_t sent = terminal_uart_write((const uint8_t *)s_ansi, written,
                                      pdMS_TO_TICKS(2000));
    if (sent < written) {
        ESP_LOGW(TAG, "menu output truncated (%u/%u bytes)", (unsigned)sent,
                 (unsigned)written);
    }
}

static void clear_screen(void)
{
    static const char clear[] = "\x1b[2J\x1b[H";
    terminal_uart_write((const uint8_t *)clear, sizeof(clear) - 1,
                        pdMS_TO_TICKS(500));
}

/* -------------------------------------------------------------------------- */
/* Menu session                                                               */
/* -------------------------------------------------------------------------- */

static void draw_edit_row(void)
{
    if (s_menu.state != MENU_STATE_EDIT) {
        return;
    }
    size_t written = 0;
    if (!menu_render_item_row(&s_menu, &s_screen, s_menu.edit_field, s_ansi,
                              sizeof(s_ansi), &written)) {
        return;
    }
    terminal_uart_write((const uint8_t *)s_ansi, written, pdMS_TO_TICKS(500));
}

static void run_menu_session(void)
{
    bool configured = config_is_configured(s_live_config);

    menu_init(&s_menu, s_live_config, now_ms());
    s_menu.save_cb = save_cb;
    s_menu.reset_cb = reset_cb;
    s_menu.reboot_cb = reboot_cb;
    fill_diagnostics(&s_menu);

    if (!configured) {
        snprintf(s_menu.status, sizeof(s_menu.status),
                 "Not configured: set Network and SSH, then Save");
    }

    s_open = true;
    board_led_set_state(BOARD_LED_MENU);
    draw(&s_menu);

    while (!menu_wants_exit(&s_menu)) {
        int key = read_key(200);
        bool redraw = false;
        bool row_only = false;

        if (key != MENU_KEY_NONE) {
            redraw = menu_handle_key(&s_menu, key, now_ms());
            /* While typing, only the edited row changes: redrawing the whole
             * 80x24 screen would cost ~2.5 s per key at 9600 baud. */
            row_only = s_menu.state == MENU_STATE_EDIT &&
                       (key == MENU_KEY_BACKSPACE ||
                        (key >= 0x20 && key <= 0x7E));
        }
        if (menu_tick(&s_menu, now_ms())) {
            redraw = true;
            row_only = false;
        }
        if (redraw) {
            if (row_only) {
                draw_edit_row();
            } else {
                fill_diagnostics(&s_menu);
                draw(&s_menu);
            }
        }
    }

    /* Keep the last screen (for example "Configuration saved") visible for the
     * time it was shown, then restore the terminal. */
    vTaskDelay(pdMS_TO_TICKS(400));
    clear_screen();

    /* Persist whatever the menu ended up with so the rest of the firmware sees
     * the same values. */
    *s_live_config = s_menu.saved;

    s_open = false;
    board_led_set_state(BOARD_LED_IDLE);

    ESP_LOGI(TAG, "menu closed (configured=%d)",
             config_is_configured(s_live_config) ? 1 : 0);
}

static void menu_task(void *arg)
{
    (void)arg;

    /* Open immediately when the device is not configured yet (FR-01-03). */
    if (!config_is_configured(s_live_config)) {
        s_open_request = true;
    }

    while (true) {
        if (s_open_request) {
            s_open_request = false;
            run_menu_session();
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void menu_start(app_config_t *live_config)
{
    s_live_config = live_config;

    BaseType_t ok = xTaskCreate(menu_task, "menu", 6144, NULL, 6, NULL);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "failed to start the menu task");
        return;
    }
    ESP_LOGI(TAG, "menu ready: short press the button to open it");
}