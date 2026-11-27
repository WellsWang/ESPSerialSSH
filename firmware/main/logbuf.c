#include "logbuf.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static char s_lines[LOGBUF_LINES][LOGBUF_LINE_MAX];
static int s_next;   /* index of the next slot to write */
static int s_count;
static SemaphoreHandle_t s_lock;
static vprintf_like_t s_original;

/* Strip the trailing newline and any embedded CR. */
static void normalise(char *text)
{
    for (char *p = text; *p != '\0'; p++) {
        if (*p == '\r' || *p == '\n') {
            *p = '\0';
            return;
        }
    }
}

static void append(const char *text)
{
    if (s_lock == NULL) {
        return;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(2)) != pdTRUE) {
        return; /* never block the logger */
    }

    char *slot = s_lines[s_next];
    strncpy(slot, text, LOGBUF_LINE_MAX - 1);
    slot[LOGBUF_LINE_MAX - 1] = '\0';
    normalise(slot);

    s_next = (s_next + 1) % LOGBUF_LINES;
    if (s_count < LOGBUF_LINES) {
        s_count++;
    }
    xSemaphoreGive(s_lock);
}

static int log_sink(const char *fmt, va_list args)
{
    char line[LOGBUF_LINE_MAX];
    va_list copy;
    va_copy(copy, args);
    int written = vsnprintf(line, sizeof(line), fmt, copy);
    va_end(copy);

    if (written > 0) {
        append(line);
    }

    /* Keep the normal console output. */
    if (s_original != NULL) {
        return s_original(fmt, args);
    }
    return written;
}

void logbuf_init(void)
{
    if (s_lock != NULL) {
        return;
    }
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        return;
    }
    memset(s_lines, 0, sizeof(s_lines));
    s_next = 0;
    s_count = 0;
    s_original = esp_log_set_vprintf(log_sink);
    ESP_LOGI("logbuf", "log ring ready (%d lines)", LOGBUF_LINES);
}

void log_set_level(int level)
{
    static const esp_log_level_t map[] = {
        ESP_LOG_ERROR, ESP_LOG_WARN, ESP_LOG_INFO, ESP_LOG_DEBUG,
    };
    esp_log_level_set("*", (level >= 0 && level <= 3) ? map[level]
                                                      : ESP_LOG_INFO);
}

void logbuf_clear(void)
{
    if (s_lock == NULL) {
        return;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(10)) != pdTRUE) {
        return;
    }
    memset(s_lines, 0, sizeof(s_lines));
    s_next = 0;
    s_count = 0;
    xSemaphoreGive(s_lock);
}

int logbuf_count(void)
{
    return s_count;
}

bool logbuf_get(int index_from_newest, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return false;
    }
    out[0] = '\0';

    if (s_lock == NULL ||
        xSemaphoreTake(s_lock, pdMS_TO_TICKS(10)) != pdTRUE) {
        return false;
    }

    bool ok = false;
    if (index_from_newest >= 0 && index_from_newest < s_count) {
        int slot = (s_next - 1 - index_from_newest + LOGBUF_LINES * 2) % LOGBUF_LINES;
        strncpy(out, s_lines[slot], cap - 1);
        out[cap - 1] = '\0';
        ok = true;
    }

    xSemaphoreGive(s_lock);
    return ok;
}