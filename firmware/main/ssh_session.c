#include "ssh_session.h"

#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "libssh2.h"
#include "ssh_client.h"
#include "terminal_uart.h"
#include "term_input.h"
#include "term_profile.h"
#include "vt100.h"
#include "wifi_manager.h"
#include "wifi_util.h"

#define TAG "session"

#define TX_BUFFER_SIZE 1024

typedef struct {
    LIBSSH2_CHANNEL *channel;
    vt100_t vt;
    term_input_t tin; /* rewrites the Freedom 100 F-key macros */

    uint8_t tx[TX_BUFFER_SIZE];
    size_t tx_len;
    uint32_t tx_dropped;

    uint32_t rx_bytes;
    uint32_t tx_bytes;

    int64_t last_keepalive_us;
    bool keepalive_configured;

    /* Last time server bytes arrived; used to release a held bottom-right
     * cell once the stream goes idle (a paused shell, not a frame tail). */
    int64_t last_rx_us;
} ssh_session_t;

static ssh_session_t s_sess;
static volatile ssh_session_state_t s_state = SESSION_STATE_IDLE;
static volatile bool s_suspended;

ssh_session_state_t ssh_session_state(void)
{
    return s_state;
}

const char *ssh_session_state_name(ssh_session_state_t state)
{
    switch (state) {
    case SESSION_STATE_IDLE:
        return "idle";
    case SESSION_STATE_CONNECTING:
        return "connecting";
    case SESSION_STATE_READY:
        return "ready";
    case SESSION_STATE_ERROR:
        return "error";
    default:
        return "?";
    }
}

static void uart_sink(void *ctx, const char *data, size_t len)
{
    (void)ctx;
    /* The Freedom 100 drops bytes in intermittent bursts: send in short
     * blocks with real idle gaps on the wire so its receiver can drain between
     * runs. terminal_uart_write only enqueues into the 4 KB TX ring; the UART
     * task keeps transmitting at 9600 baud, so sleeping here without waiting
     * for TX idle produced no gaps at all. Wait until the block has left the
     * UART, then leave the line idle for the gap. */
    const size_t chunk = 32;
    size_t off = 0;
    while (off < len) {
        size_t n = len - off;
        if (n > chunk) {
            n = chunk;
        }
        size_t sent = terminal_uart_write((const uint8_t *)data + off, n,
                                          pdMS_TO_TICKS(200));
        off += sent;
        if (sent == 0 || off >= len) {
            break;
        }
        terminal_uart_wait_tx_idle(pdMS_TO_TICKS(500));
        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

static vt100_newline_t map_newline(int mode)
{
    switch (mode) {
    case 0: /* raw */
        return VT100_NEWLINE_RAW;
    case 1: /* lf_to_crlf */
        return VT100_NEWLINE_LF_TO_CRLF;
    default:
        return VT100_NEWLINE_AUTO;
    }
}

static vt100_backspace_t map_backspace(int mode)
{
    switch (mode) {
    case 1: /* del_to_bs */
        return VT100_BS_DEL_TO_BS;
    case 2: /* bs_to_del */
        return VT100_BS_BS_TO_DEL;
    default:
        return VT100_BS_RAW;
    }
}

static vt100_utf8_t map_utf8(int mode)
{
    switch (mode) {
    case 1: /* drop */
        return VT100_UTF8_DROP;
    case 2: /* raw */
        return VT100_UTF8_RAW;
    default:
        return VT100_UTF8_REPLACE;
    }
}

ssh_err_t ssh_session_open(const app_config_t *cfg, ssh_result_t *result)
{
    memset(&s_sess, 0, sizeof(s_sess));

    ssh_err_t err = ssh_client_open(cfg, result);
    if (err != SSH_OK) {
        return err;
    }

    LIBSSH2_SESSION *session = (LIBSSH2_SESSION *)ssh_client_session_handle();
    if (session == NULL) {
        return SSH_ERR_SESSION;
    }

    s_sess.channel = libssh2_channel_open_session(session);
    if (s_sess.channel == NULL) {
        ESP_LOGE(TAG, "channel open failed");
        ssh_client_close();
        return SSH_ERR_CHANNEL;
    }

    const term_profile_t *profile = term_profile_active();
    int cols = profile->native
                   ? (int)profile->cols
                   : (cfg->serial.columns > 0 ? (int)cfg->serial.columns : 80);
    int rows = profile->native
                   ? (int)profile->rows
                   : (cfg->serial.rows > 0 ? (int)cfg->serial.rows : 24);
    const char *term = profile->term;

    term_input_init(&s_sess.tin, profile);

    if (libssh2_channel_request_pty_ex(s_sess.channel, term, (unsigned)strlen(term),
                                       NULL, 0, cols, rows, 0, 0) != 0) {
        ESP_LOGE(TAG, "PTY request failed");
        libssh2_channel_free(s_sess.channel);
        s_sess.channel = NULL;
        ssh_client_close();
        return SSH_ERR_CHANNEL;
    }

    /* Drop anything typed before the shell existed (port glitches, stray keys). */
    terminal_uart_flush();

    if (libssh2_channel_shell(s_sess.channel) != 0) {
        ESP_LOGE(TAG, "shell request failed");
        libssh2_channel_free(s_sess.channel);
        s_sess.channel = NULL;
        ssh_client_close();
        return SSH_ERR_CHANNEL;
    }

    vt100_config_t vcfg;
    vt100_default_config(&vcfg);
    vcfg.newline = map_newline((int)cfg->serial.newline_mode);
    vcfg.backspace = map_backspace((int)cfg->serial.backspace_mode);
    vcfg.utf8 = map_utf8((int)cfg->serial.utf8_fallback);
    vcfg.seven_bit = true;
    vcfg.passthrough = profile->native;
    vt100_init(&s_sess.vt, &vcfg, uart_sink, NULL);

    s_sess.last_keepalive_us = esp_timer_get_time();
    s_sess.last_rx_us = s_sess.last_keepalive_us;
    s_sess.keepalive_configured = cfg->ssh.keepalive_sec > 0;

    ssh_client_set_nonblocking(true);

    ESP_LOGI(TAG, "shell open: TERM=%s %dx%d (profile %s)", term, cols, rows,
             profile->name);
    return SSH_OK;
}

int ssh_session_poll(void)
{
    LIBSSH2_SESSION *session = (LIBSSH2_SESSION *)ssh_client_session_handle();
    if (session == NULL || s_sess.channel == NULL) {
        return -1;
    }

    if (s_suspended) {
        /* While the menu owns the terminal we deliberately do not read the
         * channel: the SSH window fills and the server blocks, so nothing is
         * lost and no local buffer is needed. Keepalives keep the link alive. */
        if (s_sess.keepalive_configured) {
            int seconds_to_next = 0;
            libssh2_keepalive_send(session, &seconds_to_next);
        }
        return 0;
    }

    int moved = 0;

    /* Server -> terminal, through the VT100 adapter. */
    for (;;) {
        char buffer[256];
        ssize_t n = libssh2_channel_read(s_sess.channel, buffer, sizeof(buffer));
        if (n > 0) {
            vt100_feed(&s_sess.vt, buffer, (size_t)n);
            s_sess.rx_bytes += (uint32_t)n;
            s_sess.last_rx_us = esp_timer_get_time();
            moved += (int)n;
            continue;
        }
        if (n == LIBSSH2_ERROR_EAGAIN) {
            break;
        }
        if (n < 0) {
            ESP_LOGW(TAG, "channel read error %d", (int)n);
            return -2;
        }
        break;
    }

    /* A bottom-right cell is held only to see whether a full-screen frame tail
     * follows. top's ESC T / ESC = arrives within the same burst; if the stream
     * has been idle for a short gap the cell is real shell output, so emit it
     * (and let the terminal scroll) rather than hide the last character. */
    if (vt100_hold_pending(&s_sess.vt) &&
        esp_timer_get_time() - s_sess.last_rx_us > 60000) {
        vt100_release_hold(&s_sess.vt);
    }

    /* Terminal -> server. F-key macros from the Freedom 100 are rewritten to
     * standard sequences before they reach the channel. */
    uint8_t input[128];
    size_t got = terminal_uart_read(input, sizeof(input), 0);
    if (got > 0) {
        char converted[512];
        size_t n = term_input_feed(&s_sess.tin, input, got, converted,
                                   sizeof(converted));
        size_t space = sizeof(s_sess.tx) - s_sess.tx_len;
        size_t copy = n < space ? n : space;
        memcpy(s_sess.tx + s_sess.tx_len, converted, copy);
        s_sess.tx_len += copy;
        if (copy < n) {
            s_sess.tx_dropped += (uint32_t)(n - copy);
        }
    }

    while (s_sess.tx_len > 0) {
        ssize_t n = libssh2_channel_write(s_sess.channel,
                                          (const char *)s_sess.tx, s_sess.tx_len);
        if (n > 0) {
            memmove(s_sess.tx, s_sess.tx + n, s_sess.tx_len - (size_t)n);
            s_sess.tx_len -= (size_t)n;
            s_sess.tx_bytes += (uint32_t)n;
            moved += (int)n;
            continue;
        }
        if (n == LIBSSH2_ERROR_EAGAIN) {
            break;
        }
        if (n < 0) {
            ESP_LOGW(TAG, "channel write error %d", (int)n);
            return -3;
        }
        break;
    }

    if (s_sess.keepalive_configured) {
        int seconds_to_next = 0;
        if (libssh2_keepalive_send(session, &seconds_to_next) < 0) {
            ESP_LOGW(TAG, "keepalive failed");
            return -3;
        }
    }

    if (libssh2_channel_eof(s_sess.channel)) {
        return -4;
    }

    return moved;
}

void ssh_session_close(void)
{
    if (s_sess.channel != NULL) {
        libssh2_channel_close(s_sess.channel);
        libssh2_channel_free(s_sess.channel);
        s_sess.channel = NULL;
    }
    vt100_flush(&s_sess.vt);
    ssh_client_close();

    if (s_sess.tx_dropped > 0) {
        ESP_LOGW(TAG, "%u input byte(s) dropped (buffer full)",
                 (unsigned)s_sess.tx_dropped);
    }
    ESP_LOGI(TAG, "session closed: %u byte(s) from SSH, %u to SSH",
             (unsigned)s_sess.rx_bytes, (unsigned)s_sess.tx_bytes);
}

bool ssh_session_is_open(void)
{
    return s_sess.channel != NULL;
}

void ssh_session_suspend(bool suspended)
{
    s_suspended = suspended;
}

void ssh_session_inject(const void *data, size_t len)
{
    if (data == NULL || len == 0) {
        return;
    }
    size_t space = sizeof(s_sess.tx) - s_sess.tx_len;
    size_t copy = len < space ? len : space;
    memcpy(s_sess.tx + s_sess.tx_len, data, copy);
    s_sess.tx_len += copy;
    if (copy < len) {
        s_sess.tx_dropped += (uint32_t)(len - copy);
    }
}

void ssh_session_get_counters(uint32_t *rx_from_ssh, uint32_t *tx_to_ssh)
{
    if (rx_from_ssh != NULL) {
        *rx_from_ssh = s_sess.rx_bytes;
    }
    if (tx_to_ssh != NULL) {
        *tx_to_ssh = s_sess.tx_bytes;
    }
}

void ssh_session_get_vt100_stats(vt100_stats_t *out)
{
    if (out != NULL) {
        vt100_get_stats(&s_sess.vt, out);
    }
}

/* -------------------------------------------------------------------------- */
/* Background task                                                            */
/* -------------------------------------------------------------------------- */

static bool ssh_config_changed(const app_config_t *snapshot,
                               const app_config_t *live)
{
    return memcmp(&snapshot->ssh, &live->ssh, sizeof(cfg_ssh_t)) != 0;
}

static void session_task(void *arg)
{
    const app_config_t *cfg = (const app_config_t *)arg;
    int attempt = 0;

    /* Wait for Wi-Fi instead of burning the first connect attempt. */
    wifi_status_t wifi;
    memset(&wifi, 0, sizeof(wifi));
    for (int i = 0; i < 120; i++) {
        wifi_manager_get_status(&wifi);
        if (wifi.state == WIFI_STATE_CONNECTED) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    if (wifi.state == WIFI_STATE_CONNECTED) {
        ESP_LOGI(TAG, "Wi-Fi ready (ip %s), opening the shell", wifi.ip);
    } else {
        ESP_LOGW(TAG, "Wi-Fi not connected yet, trying anyway");
    }

    for (;;) {
        if (!config_is_configured(cfg)) {
            s_state = SESSION_STATE_IDLE;
            vTaskDelay(pdMS_TO_TICKS(2000));
            continue;
        }

        s_state = SESSION_STATE_CONNECTING;
        ssh_result_t result;
        ssh_err_t err = ssh_session_open(cfg, &result);
        if (err != SSH_OK) {
            s_state = SESSION_STATE_ERROR;

            /* Bad credentials or an untrusted host key must not be retried in a
             * loop: wait until the user changes the settings. */
            if (err == SSH_ERR_AUTH || err == SSH_ERR_HOST_KEY_MISMATCH ||
                err == SSH_ERR_HOST_KEY_NEW || err == SSH_ERR_NOT_CONFIGURED) {
                ESP_LOGE(TAG, "stopping: %s", result.message[0]
                                                 ? result.message
                                                 : ssh_err_text(err));
                ESP_LOGW(TAG, "open the menu and fix the SSH settings to retry");

                app_config_t snapshot = *cfg;
                while (!ssh_config_changed(&snapshot, cfg)) {
                    vTaskDelay(pdMS_TO_TICKS(2000));
                }
                ESP_LOGI(TAG, "SSH settings changed, retrying");
                attempt = 0;
                continue;
            }

            attempt++;
            uint32_t delay_s = wifi_backoff_delay(attempt);
            ESP_LOGE(TAG, "connect failed: %s", result.message[0]
                                                    ? result.message
                                                    : ssh_err_text(err));
            ESP_LOGW(TAG, "retrying in %u s", (unsigned)delay_s);
            vTaskDelay(pdMS_TO_TICKS(delay_s * 1000));
            continue;
        }

        s_state = SESSION_STATE_READY;
        attempt = 0;
        int64_t started = esp_timer_get_time();
        int reason = 0;

        while (true) {
            reason = ssh_session_poll();
            if (reason < 0) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
        }

        int64_t elapsed_s = (esp_timer_get_time() - started) / 1000000;
        ESP_LOGW(TAG, "session ended (%d) after %lld s", reason,
                 (long long)elapsed_s);
        ssh_session_close();
        s_state = SESSION_STATE_CONNECTING;

        /* Sending a newline lets the terminal see the shell end cleanly. */
        static const char goodbye[] = "\r\n[disconnected]\r\n";
        terminal_uart_write((const uint8_t *)goodbye, sizeof(goodbye) - 1,
                            pdMS_TO_TICKS(200));

        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

void ssh_session_start(const app_config_t *cfg)
{
    if (xTaskCreate(session_task, "ssh_session", 8192, (void *)cfg, 5, NULL) !=
        pdPASS) {
        ESP_LOGE(TAG, "cannot start the session task");
    }
}