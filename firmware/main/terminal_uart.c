#include "terminal_uart.h"

#include <stdbool.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "ring_buffer.h"

#define TAG "terminal_uart"

#define UART_PORT            UART_NUM_1
#define RX_RING_SIZE         4096
#define TX_RING_SIZE         4096
#define UART_RX_DRIVER_SIZE  2048
#define UART_EVENT_QUEUE_LEN 20
#define UART_TASK_STACK      4096
#define UART_TASK_PRIORITY   10
#define UART_READ_CHUNK      256
#define UART_WRITE_CHUNK     128

static void delay_ms(uint32_t ms)
{
    TickType_t ticks = pdMS_TO_TICKS(ms);
    if (ticks == 0) {
        ticks = 1;
    }
    vTaskDelay(ticks);
}

static ring_buffer_t s_rx_ring;
static ring_buffer_t s_tx_ring;
static uint8_t s_rx_storage[RX_RING_SIZE];
static uint8_t s_tx_storage[TX_RING_SIZE];

static QueueHandle_t s_uart_queue;
static TaskHandle_t s_rx_task;
static TaskHandle_t s_tx_task;
static terminal_uart_stats_t s_stats;
static terminal_uart_config_t s_config;
static bool s_initialized;
static volatile bool s_tx_busy;

static uart_word_length_t to_word_length(uint8_t data_bits)
{
    switch (data_bits) {
    case 5:
        return UART_DATA_5_BITS;
    case 6:
        return UART_DATA_6_BITS;
    case 7:
        return UART_DATA_7_BITS;
    default:
        return UART_DATA_8_BITS;
    }
}

static uart_parity_t to_parity(terminal_uart_parity_t parity)
{
    switch (parity) {
    case TERM_UART_PARITY_EVEN:
        return UART_PARITY_EVEN;
    case TERM_UART_PARITY_ODD:
        return UART_PARITY_ODD;
    default:
        return UART_PARITY_DISABLE;
    }
}

static uart_stop_bits_t to_stop_bits(uint8_t stop_bits)
{
    return (stop_bits == 2) ? UART_STOP_BITS_2 : UART_STOP_BITS_1;
}

static void build_uart_config(const terminal_uart_config_t *config, uart_config_t *out)
{
    memset(out, 0, sizeof(*out));
    out->baud_rate = config->baud;
    out->data_bits = to_word_length(config->data_bits);
    out->parity = to_parity(config->parity);
    out->stop_bits = to_stop_bits(config->stop_bits);
    out->flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    out->rx_flow_ctrl_thresh = 0;
    out->source_clk = UART_SCLK_DEFAULT;
}

static void uart_rx_task(void *arg)
{
    (void)arg;
    uart_event_t event;
    uint8_t buffer[UART_READ_CHUNK];

    while (true) {
        if (xQueueReceive(s_uart_queue, &event, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        switch (event.type) {
        case UART_DATA: {
            size_t remaining = event.size;
            while (remaining > 0) {
                size_t chunk = (remaining < sizeof(buffer)) ? remaining : sizeof(buffer);
                int read = uart_read_bytes(UART_PORT, buffer, chunk, pdMS_TO_TICKS(100));
                if (read <= 0) {
                    break;
                }
                size_t written = ring_buffer_write(&s_rx_ring, buffer, (size_t)read);
                s_stats.rx_bytes += (uint32_t)written;
                if (written < (size_t)read) {
                    s_stats.rx_overflow += (uint32_t)((size_t)read - written);
                }
                remaining -= (size_t)read;
            }
            break;
        }
        case UART_FRAME_ERR:
            s_stats.frame_errors++;
            break;
        case UART_PARITY_ERR:
            s_stats.parity_errors++;
            break;
        case UART_BREAK:
            s_stats.break_events++;
            break;
        case UART_BUFFER_FULL:
        case UART_FIFO_OVF:
            s_stats.fifo_overflow++;
            break;
        default:
            break;
        }
    }
}

static void uart_tx_task(void *arg)
{
    (void)arg;
    uint8_t buffer[UART_WRITE_CHUNK];

    while (true) {
        if (ring_buffer_used(&s_tx_ring) == 0) {
            delay_ms(2);
            continue;
        }

        /* From here until uart_write_bytes returns (or uart_tx_task is done
         * feeding the hardware FIFO), the ring may be empty while bytes are
         * still queued in the UART. terminal_uart_wait_tx_idle watches this
         * flag together with the ring and uart_wait_tx_done. */
        s_tx_busy = true;
        __sync_synchronize();
        size_t count = ring_buffer_read(&s_tx_ring, buffer, sizeof(buffer));
        if (count == 0) {
            __sync_synchronize();
            s_tx_busy = false;
            continue;
        }

        int written = uart_write_bytes(UART_PORT, (const char *)buffer, count);
        if (written > 0) {
            s_stats.tx_bytes += (uint32_t)written;
        }
        if (written < 0) {
            s_stats.tx_dropped += (uint32_t)count;
        }
        __sync_synchronize();
        s_tx_busy = false;
    }
}

esp_err_t terminal_uart_init(const terminal_uart_config_t *config)
{
    if (config == NULL || config->baud <= 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    s_config = *config;
    ring_buffer_init(&s_rx_ring, s_rx_storage, sizeof(s_rx_storage));
    ring_buffer_init(&s_tx_ring, s_tx_storage, sizeof(s_tx_storage));
    memset(&s_stats, 0, sizeof(s_stats));

    uart_config_t uart_config;
    build_uart_config(config, &uart_config);

    esp_err_t err = uart_driver_install(UART_PORT,
                                        UART_RX_DRIVER_SIZE,
                                        0,
                                        UART_EVENT_QUEUE_LEN,
                                        &s_uart_queue,
                                        0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_driver_install failed: %s", esp_err_to_name(err));
        return err;
    }

    err = uart_param_config(UART_PORT, &uart_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_param_config failed: %s", esp_err_to_name(err));
        return err;
    }

    err = uart_set_pin(UART_PORT,
                       config->tx_gpio,
                       config->rx_gpio,
                       UART_PIN_NO_CHANGE,
                       UART_PIN_NO_CHANGE);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_set_pin failed: %s", esp_err_to_name(err));
        return err;
    }

    BaseType_t ok = xTaskCreate(uart_rx_task, "uart_rx", UART_TASK_STACK, NULL,
                                UART_TASK_PRIORITY, &s_rx_task);
    if (ok != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    ok = xTaskCreate(uart_tx_task, "uart_tx", UART_TASK_STACK, NULL,
                     UART_TASK_PRIORITY, &s_tx_task);
    if (ok != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    s_initialized = true;
    ESP_LOGI(TAG, "UART1 ready: %d %u%c%u, TX=GPIO%d RX=GPIO%d",
             config->baud,
             config->data_bits,
             config->parity == TERM_UART_PARITY_NONE ? 'N'
                 : (config->parity == TERM_UART_PARITY_EVEN ? 'E' : 'O'),
             config->stop_bits,
             config->tx_gpio,
             config->rx_gpio);
    return ESP_OK;
}

esp_err_t terminal_uart_set_config(const terminal_uart_config_t *config)
{
    if (!s_initialized || config == NULL || config->baud <= 0) {
        return ESP_ERR_INVALID_ARG;
    }

    uart_config_t uart_config;
    build_uart_config(config, &uart_config);

    esp_err_t err = uart_param_config(UART_PORT, &uart_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart_param_config failed: %s", esp_err_to_name(err));
        return err;
    }

    s_config = *config;
    terminal_uart_flush();
    return ESP_OK;
}

esp_err_t terminal_uart_set_loopback(bool enable)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    return uart_set_loop_back(UART_PORT, enable);
}

void terminal_uart_flush(void)
{
    uart_flush_input(UART_PORT);
    ring_buffer_reset(&s_rx_ring);
    ring_buffer_reset(&s_tx_ring);
}

size_t terminal_uart_write(const uint8_t *data, size_t len, TickType_t timeout)
{
    if (data == NULL || len == 0) {
        return 0;
    }

    size_t total = 0;
    TickType_t start = xTaskGetTickCount();

    while (total < len) {
        size_t written = ring_buffer_write(&s_tx_ring, data + total, len - total);
        total += written;
        if (total == len || timeout == 0) {
            break;
        }
        if ((xTaskGetTickCount() - start) >= timeout) {
            break;
        }
        delay_ms(2);
    }

    if (total < len) {
        s_stats.tx_dropped += (uint32_t)(len - total);
    }
    return total;
}

bool terminal_uart_wait_tx_idle(TickType_t timeout)
{
    if (!s_initialized) {
        return false;
    }

    TickType_t start = xTaskGetTickCount();
    for (;;) {
        __sync_synchronize();
        if (ring_buffer_used(&s_tx_ring) == 0 && !s_tx_busy) {
            TickType_t elapsed = xTaskGetTickCount() - start;
            TickType_t remain = (elapsed >= timeout) ? 0 : (timeout - elapsed);
            if (uart_wait_tx_done(UART_PORT, remain) == ESP_OK) {
                __sync_synchronize();
                if (ring_buffer_used(&s_tx_ring) == 0 && !s_tx_busy) {
                    return true;
                }
            }
        }
        if ((xTaskGetTickCount() - start) >= timeout) {
            return false;
        }
        delay_ms(1);
    }
}

size_t terminal_uart_read(uint8_t *data, size_t len, TickType_t timeout)
{
    if (data == NULL || len == 0) {
        return 0;
    }

    size_t total = 0;
    TickType_t start = xTaskGetTickCount();

    while (total < len) {
        size_t read = ring_buffer_read(&s_rx_ring, data + total, len - total);
        total += read;
        if (total == len || timeout == 0) {
            break;
        }
        if ((xTaskGetTickCount() - start) >= timeout) {
            break;
        }
        delay_ms(2);
    }
    return total;
}

void terminal_uart_get_stats(terminal_uart_stats_t *out)
{
    if (out != NULL) {
        *out = s_stats;
    }
}

void terminal_uart_reset_stats(void)
{
    memset(&s_stats, 0, sizeof(s_stats));
}
