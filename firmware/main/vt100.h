/*
 * Streaming VT100/ANSI adaptation layer.
 *
 * Takes arbitrary bytes from an SSH session (UTF-8, ANSI escapes, control
 * characters) and produces a safe 7-bit stream for a VT100 terminal: supported
 * SGR attributes pass through, colours and unsupported sequences are consumed,
 * UTF-8 is degraded to ASCII, box drawing becomes DEC Special Graphics, and
 * OSC/DCS/APC/PM payloads never reach the terminal.
 *
 * No dynamic memory, no screen buffer: state is bounded by the struct.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vt100_charset.h"

typedef enum {
    VT100_NEWLINE_RAW = 0,
    VT100_NEWLINE_LF_TO_CRLF,
    VT100_NEWLINE_AUTO,
} vt100_newline_t;

typedef enum {
    VT100_BS_RAW = 0,
    VT100_BS_DEL_TO_BS,
    VT100_BS_BS_TO_DEL,
} vt100_backspace_t;

typedef enum {
    VT100_UTF8_REPLACE = 0,
    VT100_UTF8_DROP,
    VT100_UTF8_RAW,
} vt100_utf8_t;

typedef struct {
    vt100_newline_t newline;
    vt100_backspace_t backspace;
    vt100_utf8_t utf8;
    bool seven_bit;
    bool clear_on_alt_screen;
    /* Native terminal (TeleVideo 910): emit ESC and the following bytes
     * untouched instead of interpreting ANSI/DEC sequences. UTF-8 is still
     * degraded to 7-bit ASCII and newline/backspace policies still apply. */
    bool passthrough;
} vt100_config_t;

typedef void (*vt100_write_fn)(void *ctx, const char *data, size_t len);

typedef struct {
    uint32_t bytes_in;
    uint32_t bytes_out;
    uint32_t invalid_utf8;
    uint32_t dropped_sequences;
    uint32_t sequence_overflow;
    uint32_t color_dropped;
    uint32_t controls_dropped;
    uint32_t alt_screen_switches;
} vt100_stats_t;

#define VT100_PARAM_MAX       64
#define VT100_OUT_BUF         160
#define VT100_SEQUENCE_LIMIT  512

typedef enum {
    VT100_STATE_GROUND = 0,
    VT100_STATE_ESC,
    VT100_STATE_ESC_CHARSET,
    VT100_STATE_ESC_HASH,
    VT100_STATE_CSI,
    VT100_STATE_OSC,
    VT100_STATE_STRING,
    VT100_STATE_STRING_ESC,
} vt100_state_t;

/* Passthrough (native terminal) states: consume ANSI CSI/OSC/DCS but pass the
 * two-byte sequences the TeleVideo 910 understands (ESC =, ESC G, ESC T, ...). */
typedef enum {
    TERM_PT_TEXT = 0,
    TERM_PT_ESC,
    TERM_PT_CSI,        /* ESC [ ... final: consumed entirely */
    TERM_PT_OSC,        /* ESC ] ... BEL or ESC \ terminates */
    TERM_PT_DCS,        /* ESC P/X/^/_ ... ESC \ terminates */
    TERM_PT_STRING_ESC, /* ESC seen inside an OSC/DCS payload */
} term_pt_state_t;

typedef struct {
    vt100_config_t cfg;
    vt100_write_fn write;
    void *ctx;

    vt100_state_t state;
    char params[VT100_PARAM_MAX];
    size_t params_len;
    bool params_overflow;
    bool charset_g1;

    uint32_t string_len;
    bool string_overflow;

    utf8_decoder_t utf8_dec;

    char out[VT100_OUT_BUF];
    size_t out_len;
    char last_char;

    bool g0_graphics;

    term_pt_state_t pt_state;

    vt100_stats_t stats;
} vt100_t;

void vt100_default_config(vt100_config_t *cfg);
void vt100_init(vt100_t *vt, const vt100_config_t *cfg, vt100_write_fn write,
                void *ctx);

/* Feed a chunk. Output is delivered through the write callback. */
void vt100_feed(vt100_t *vt, const void *data, size_t len);

/* Finish the stream: a partial UTF-8 sequence becomes the fallback character
 * and buffered output is flushed. */
void vt100_flush(vt100_t *vt);

void vt100_get_stats(const vt100_t *vt, vt100_stats_t *out);

/* Unit tests: number of failed checks. */
int vt100_test_run(void);