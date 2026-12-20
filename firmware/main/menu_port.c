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
#include "term_input.h"
#include "term_strap.h"
#include "logbuf.h"
#include "ssh_client.h"
#include "ssh_session.h"
#include "wifi_manager.h"

#define TAG "menu_port"

#define ANSI_BUF_SIZE 16384

static menu_t s_menu;
static menu_screen_t s_screen;   /* what the terminal currently shows */
static menu_screen_t s_next;     /* freshly rendered frame */
static char s_ansi[ANSI_BUF_SIZE];

static app_config_t *s_live_config;
static volatile bool s_open_request;
static volatile bool s_factory_request;
static volatile bool s_open;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void menu_request_open(void)
{
    s_open_request = true;
}

void menu_request_factory_reset(void)
{
    s_factory_request = true;
}

bool menu_is_open(void)
{
    return s_open;
}

/* -------------------------------------------------------------------------- */
/* Key decoding                                                               */
/* -------------------------------------------------------------------------- */

static int map_term_key(term_key_t key)
{
    switch (key) {
    case TERM_KEY_UP:
        return MENU_KEY_UP;
    case TERM_KEY_DOWN:
        return MENU_KEY_DOWN;
    case TERM_KEY_LEFT:
        return MENU_KEY_LEFT;
    case TERM_KEY_RIGHT:
        return MENU_KEY_RIGHT;
    case TERM_KEY_ENTER:
        return MENU_KEY_ENTER;
    case TERM_KEY_BACKSPACE:
        return MENU_KEY_BACKSPACE;
    case TERM_KEY_REDRAW:
        return MENU_KEY_REDRAW;
    default:
        return MENU_KEY_NONE;
    }
}

#define KEY_RAW_MAX   12   /* longest key sequence kept for the probe line */
#define KEY_ESC_GAP_MS 40  /* max gap between the bytes of one sequence */

static uint8_t s_key_raw[KEY_RAW_MAX];
static uint8_t s_key_raw_len;

/* A byte read ahead while deciding whether ^A starts an F-key macro. */
static uint8_t s_pending_byte;
static bool s_has_pending;

/* Last F-key recognised by read_key, shown on the status line. */
static int s_fkey_display;

static void key_raw_reset(void)
{
    s_key_raw_len = 0;
}

static void key_raw_add(uint8_t byte)
{
    if (s_key_raw_len < sizeof(s_key_raw)) {
        s_key_raw[s_key_raw_len++] = byte;
    }
}

/* Read one byte of a key sequence and remember it for the probe line. */
static bool key_read(uint8_t *out, uint32_t timeout_ms)
{
    if (terminal_uart_read(out, 1, pdMS_TO_TICKS(timeout_ms)) == 0) {
        return false;
    }
    key_raw_add(*out);
    return true;
}

static int read_key(const term_profile_t *profile, uint32_t timeout_ms)
{
    uint8_t ch;

    key_raw_reset();
    if (s_has_pending) {
        ch = s_pending_byte;
        s_has_pending = false;
        key_raw_add(ch);
    } else if (terminal_uart_read(&ch, 1, pdMS_TO_TICKS(timeout_ms)) == 0) {
        return MENU_KEY_NONE;
    } else {
        key_raw_add(ch);
    }

    /* The Freedom 100 F-keys arrive as ^A + @..I (+ a closing CR). The menu
     * has no function-key actions, so recognise and swallow the whole macro
     * instead of letting it open pages by accident. */
    if (profile->native && ch == 0x01) {
        uint8_t marker;
        if (key_read(&marker, KEY_ESC_GAP_MS)) {
            int fkey = term_input_fkey_from_bytes(0x01, marker);
            if (fkey > 0) {
                uint8_t cr;
                if (key_read(&cr, KEY_ESC_GAP_MS) && cr != 0x0D) {
                    s_pending_byte = cr;
                    s_has_pending = true;
                }
                s_key_raw_len = 0; /* known key: no probe line */
                s_fkey_display = fkey;
                return MENU_KEY_NONE;
            }
            s_pending_byte = marker;
            s_has_pending = true;
        }
        return MENU_KEY_NONE; /* lone ^A stays unmapped */
    }

    if (ch == 0x1B) {
        uint8_t first;
        if (!key_read(&first, KEY_ESC_GAP_MS)) {
            return MENU_KEY_ESC;
        }
        if (profile->native) {
            /* ADM-3A style escapes: H/J/K/L = left/down/up/right, matching
             * the ^H/^J/^K/^L control characters. */
            switch (first) {
            case 'H':
                return MENU_KEY_LEFT;
            case 'J':
                return MENU_KEY_DOWN;
            case 'K':
                return MENU_KEY_UP;
            case 'L':
                return MENU_KEY_RIGHT;
            default:
                break;
            }
        }
        if (first != '[' && first != 'O') {
            return MENU_KEY_ESC;
        }
        /* CSI/SS3: skip parameters and intermediates until the final byte,
         * so ESC [ 1 ; 5 B still resolves to "down". */
        for (int i = 0; i < 8; i++) {
            uint8_t second;
            if (!key_read(&second, KEY_ESC_GAP_MS)) {
                return MENU_KEY_ESC;
            }
            if (second < 0x40 || second > 0x7E) {
                continue; /* parameter (0x20..0x3F) or intermediate */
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
            case 'H':
                return MENU_KEY_UP;   /* Home */
            case 'F':
                return MENU_KEY_DOWN; /* End */
            default:
                return MENU_KEY_NONE;
            }
        }
        return MENU_KEY_NONE;
    }

    int mapped = map_term_key(term_profile_key_special(profile, ch));
    if (mapped != MENU_KEY_NONE) {
        return mapped;
    }

    return (ch >= 0x20 && ch < 0x7F) ? ch : MENU_KEY_NONE;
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

static bool forget_hostkey_cb(void *ctx)
{
    (void)ctx;
    ssh_client_forget_hostkey();
    return true;
}

static void log_clear_cb(void *ctx)
{
    (void)ctx;
    logbuf_clear();
}

static bool ssh_test_cb(const app_config_t *cfg, char *status, size_t cap,
                        void *ctx)
{
    (void)ctx;
    ssh_result_t result;
    char output[192];
    size_t out_len = 0;

    ESP_LOGI(TAG, "SSH test requested: %s@%s:%u", cfg->ssh.username,
             cfg->ssh.host, (unsigned)cfg->ssh.port);

    ssh_err_t err = ssh_client_test(cfg, &result, output, sizeof(output),
                                    &out_len);
    if (err != SSH_OK) {
        snprintf(status, cap, "%s", result.message[0] ? result.message
                                                      : ssh_err_text(err));
        return false;
    }

    char *newline = strchr(output, '\n');
    if (newline != NULL) {
        *newline = '\0';
    }
    snprintf(status, cap, "OK in %u ms: %s", (unsigned)result.elapsed_ms,
             output);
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
    snprintf(menu->diag.version, sizeof(menu->diag.version), "P14 / IDF %s",
             esp_get_idf_version());
    term_strap_describe(menu->diag.term, sizeof(menu->diag.term));

    menu->ssh.state[0] = '\0';
    snprintf(menu->ssh.state, sizeof(menu->ssh.state), "%s",
             ssh_session_state_name(ssh_session_state()));
    ssh_session_get_counters(&menu->ssh.rx_bytes, &menu->ssh.tx_bytes);

    char fingerprint[96];
    if (ssh_client_stored_fingerprint(fingerprint, sizeof(fingerprint))) {
        snprintf(menu->hostkey, sizeof(menu->hostkey), "%s", fingerprint);
    } else {
        menu->hostkey[0] = '\0';
    }

    terminal_uart_stats_t uart;
    terminal_uart_get_stats(&uart);
    menu->uart_overflow = uart.rx_overflow;
    menu->uart_frame = uart.frame_errors;
    menu->uart_parity = uart.parity_errors;

    vt100_stats_t vt;
    memset(&vt, 0, sizeof(vt));
    ssh_session_get_vt100_stats(&vt);
    menu->vt_utf8 = vt.invalid_utf8;
    menu->vt_sequences = vt.dropped_sequences + vt.sequence_overflow;

    wifi_status_t wifi;
    wifi_manager_get_status(&wifi);
    snprintf(menu->wifi.state, sizeof(menu->wifi.state), "%s",
             wifi_state_name(wifi.state));
    snprintf(menu->wifi.ip, sizeof(menu->wifi.ip), "%s", wifi.ip);
    snprintf(menu->wifi.gateway, sizeof(menu->wifi.gateway), "%s", wifi.gateway);
    menu->wifi.rssi = wifi.rssi;
    menu->wifi.reconnects = wifi.reconnects;
    snprintf(menu->wifi.error, sizeof(menu->wifi.error), "%s", wifi.last_error);
}

static void fill_logs(menu_t *menu)
{
    int total = logbuf_count();
    int max_offset = total > MENU_LOG_LINES ? total - MENU_LOG_LINES : 0;
    if (menu->log_offset > max_offset) {
        menu->log_offset = max_offset;
    }
    if (menu->log_offset < 0) {
        menu->log_offset = 0;
    }

    menu->log_count = 0;
    for (int i = 0; i < MENU_LOG_LINES; i++) {
        if (!logbuf_get(menu->log_offset + i, menu->log_lines[i],
                        MENU_LOG_WIDTH)) {
            break;
        }
        menu->log_count++;
    }
}

/* The terminal (Liberty Freedom 100) drops bytes in intermittent bursts, so a
 * full redraw must be as small as possible and sent slowly: chunk at 16 B with
 * a 30 ms idle between chunks lets its receiver drain between runs. Full frame
 * is ~0.5 KB now (~1 s wall time); a second auto-redraw was tried and made
 * things worse, so repainting is left to Ctrl+R. */
#define MENU_TX_CHUNK 16
#define MENU_TX_GAP_MS 30

static size_t paced_write(const uint8_t *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        size_t n = len - off;
        if (n > MENU_TX_CHUNK) {
            n = MENU_TX_CHUNK;
        }
        size_t sent = terminal_uart_write(buf + off, n, pdMS_TO_TICKS(1000));
        off += sent;
        if (sent == 0 || off >= len) {
            break;
        }
        /* Wait for the chunk to actually leave the UART before the idle gap;
         * terminal_uart_write alone only queues it in the TX ring. */
        terminal_uart_wait_tx_idle(pdMS_TO_TICKS(1000));
        vTaskDelay(pdMS_TO_TICKS(MENU_TX_GAP_MS));
    }
    return off;
}

static void draw(bool force_full)
{
    fill_diagnostics(&s_menu);
    if (s_menu.state == MENU_STATE_LOGS) {
        fill_logs(&s_menu);
    }
    menu_render(&s_menu, &s_next);

    size_t written = 0;
    int rows = 0;
    if (!menu_screen_diff_ex(term_profile_active(),
                             force_full ? NULL : &s_screen, &s_next, s_ansi,
                             sizeof(s_ansi), &written, &rows)) {
        ESP_LOGE(TAG, "screen does not fit the %u byte output buffer",
                 (unsigned)sizeof(s_ansi));
        return;
    }

    s_screen = s_next;

    if (rows == 0 || written == 0) {
        return; /* nothing visible changed */
    }

    size_t sent = paced_write((const uint8_t *)s_ansi, written);
    if (sent < written) {
        ESP_LOGW(TAG, "menu output truncated (%u/%u bytes)", (unsigned)sent,
                 (unsigned)written);
    }
}

static void clear_screen(void)
{
    char seq[16];
    size_t len = term_profile_clear(term_profile_active(), seq, sizeof(seq));
    if (len > 0) {
        paced_write((const uint8_t *)seq, len);
    }
}

/* Troubleshooting aid: show the raw bytes of an unrecognised key on the
 * status line, so a non-standard keyboard encoding can be read. */
static void format_key_hex(char *out, size_t cap)
{
    size_t off = 0;

    for (uint8_t i = 0; i < s_key_raw_len && off + 3 < cap; i++) {
        off += (size_t)snprintf(out + off, cap - off, "%s%02X",
                                i == 0 ? "" : " ", s_key_raw[i]);
    }
}

static void show_key_probe(void)
{
    char hex[KEY_RAW_MAX * 3];

    format_key_hex(hex, sizeof(hex));
    snprintf(s_menu.status, sizeof(s_menu.status), "key: %s", hex);
    draw(false);
}

/* -------------------------------------------------------------------------- */
/* Menu session                                                               */
/* -------------------------------------------------------------------------- */

/* Drain scan results into the menu once the driver reports completion. */
static void poll_scan(void)
{
    if (s_menu.state != MENU_STATE_SCAN) {
        return;
    }

    if (s_menu.scan_request) {
        s_menu.scan_request = false;
        s_menu.scan.scanning = true;
        wifi_manager_scan_start();
        return;
    }

    if (!s_menu.scan.scanning) {
        return;
    }

    int total = wifi_manager_scan_get(s_menu.scan.entries, MENU_SCAN_MAX);
    if (total < 0) {
        return; /* still scanning */
    }

    s_menu.scan.count = total > MENU_SCAN_MAX ? MENU_SCAN_MAX : total;
    s_menu.scan.selected = 0;
    s_menu.scan.scanning = false;
    draw(false);
}

static void run_menu_session(bool factory_reset)
{
    bool configured = config_is_configured(s_live_config);

    /* Stop forwarding before drawing: the session keeps running (and buffers
     * its output) so the SSH connection survives the menu. */
    ssh_session_suspend(true);

    menu_init(&s_menu, s_live_config, now_ms());
    menu_set_profile(&s_menu, term_profile_active());
    s_menu.save_cb = save_cb;
    s_menu.reset_cb = reset_cb;
    s_menu.reboot_cb = reboot_cb;
    s_menu.ssh_test_cb = ssh_test_cb;
    s_menu.forget_hostkey_cb = forget_hostkey_cb;
    s_menu.log_clear_cb = log_clear_cb;
    fill_diagnostics(&s_menu);

    if (factory_reset) {
        s_menu.page = 3; /* System */
        s_menu.confirm_action = MENU_ACTION_FACTORY_RESET;
        s_menu.state = MENU_STATE_CONFIRM;
    }

    if (!configured) {
        snprintf(s_menu.status, sizeof(s_menu.status),
                 "Not configured: set Network and SSH, then Save");
    } else if (ssh_session_state() == SESSION_STATE_READY) {
        snprintf(s_menu.status, sizeof(s_menu.status),
                 "Session suspended: finish the menu to return to the shell");
    }

    /* Anything typed while the shell was running must not leak into the menu. */
    terminal_uart_flush();

    s_open = true;
    board_led_set_state(BOARD_LED_MENU);
    ESP_LOGI(TAG, "menu opened (factory_reset=%d, session=%s, profile=%s)",
             factory_reset ? 1 : 0,
             ssh_session_state_name(ssh_session_state()),
             term_profile_active()->name);
    draw(true);

    while (!menu_wants_exit(&s_menu)) {
        int key = read_key(term_profile_active(), 200);

        if (key == MENU_KEY_REDRAW) {
            draw(true); /* Ctrl+L (VT100) or Ctrl+R (TVI910): full repaint */
            continue;
        }
        if (key == MENU_KEY_NONE) {
            /* Unmapped bytes: show them so a non-standard key can be read. */
            if (s_fkey_display > 0) {
                snprintf(s_menu.status, sizeof(s_menu.status), "key: F%d",
                         s_fkey_display);
                s_fkey_display = 0;
                draw(false);
            } else if (s_key_raw_len > 0) {
                show_key_probe();
            }
        } else {
            bool was_probe = strncmp(s_menu.status, "key: ", 5) == 0;
            bool handled = menu_handle_key(&s_menu, key, now_ms());
            if (handled || was_probe) {
                draw(false);
            } else if (key >= 0x20 && key < 0x7F &&
                       (s_menu.state == MENU_STATE_MAIN ||
                        s_menu.state == MENU_STATE_PAGE)) {
                show_key_probe();
            }
        }
        poll_scan();
        if (s_menu.state == MENU_STATE_LOGS) {
            static int ticks;
            if (++ticks >= 10) {
                ticks = 0;
                draw(false); /* keep the log page live */
            }
        }
        if (menu_tick(&s_menu, now_ms())) {
            draw(false);
        }
    }

    /* Keep the last screen (for example "Configuration saved") visible for the
     * time it was shown, then restore the terminal. */
    vTaskDelay(pdMS_TO_TICKS(400));
    clear_screen();

    /* Persist whatever the menu ended up with so the rest of the firmware sees
     * the same values, and hand new Wi-Fi settings to the manager. */
    bool wifi_changed = memcmp(&s_live_config->wifi, &s_menu.saved.wifi,
                               sizeof(cfg_wifi_t)) != 0;
    *s_live_config = s_menu.saved;

    log_set_level((int)s_live_config->system.log_level);

    if (wifi_changed) {
        ESP_LOGI(TAG, "Wi-Fi settings changed, applying them");
        wifi_manager_apply(s_live_config);
    }

    if (ssh_session_state() == SESSION_STATE_READY) {
        /* Ask the shell for a fresh prompt; the buffered output follows. */
        ssh_session_inject("\r", 1);
    }
    ssh_session_suspend(false);

    s_open = false;
    board_led_set_state(BOARD_LED_CONNECTING);

    ESP_LOGI(TAG, "menu closed (configured=%d)",
             config_is_configured(s_live_config) ? 1 : 0);
}

static void update_led(void)
{
    if (s_open) {
        return; /* the menu owns the LED while it is open */
    }

    switch (ssh_session_state()) {
    case SESSION_STATE_READY:
        board_led_set_state(BOARD_LED_SESSION);
        break;
    case SESSION_STATE_ERROR:
        board_led_set_state(BOARD_LED_ERROR);
        break;
    default:
        board_led_set_state(BOARD_LED_CONNECTING);
        break;
    }
}

static void menu_task(void *arg)
{
    (void)arg;

    /* Open immediately when the device is not configured yet (FR-01-03). */
    if (!config_is_configured(s_live_config)) {
        s_open_request = true;
    }

    while (true) {
        if (s_open_request || s_factory_request) {
            bool factory_reset = s_factory_request;
            s_open_request = false;
            s_factory_request = false;
            run_menu_session(factory_reset);
        }
        update_led();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void menu_start(app_config_t *live_config)
{
    s_live_config = live_config;
    ssh_client_init();

    BaseType_t ok = xTaskCreate(menu_task, "menu", 6144, NULL, 6, NULL);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "failed to start the menu task");
        return;
    }
    ESP_LOGI(TAG, "menu ready: short press the button to open it");
}