/*
 * Last-N log lines kept in RAM for the diagnostics log page (P9-03).
 *
 * The ring is filled by a vprintf hook installed with esp_log_set_vprintf(), so
 * every ESP_LOGx line is captured without touching call sites.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>

#define LOGBUF_LINES     32
#define LOGBUF_LINE_MAX  96

void logbuf_init(void);
void logbuf_clear(void);
int logbuf_count(void);

/* Map cfg_log_t (0=error .. 3=debug) onto the ESP-IDF log level. */
void log_set_level(int level);

/* index 0 = newest. Returns false when the ring is shorter than index+1. */
bool logbuf_get(int index_from_newest, char *out, size_t cap);