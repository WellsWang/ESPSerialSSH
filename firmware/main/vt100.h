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
    /* Native terminal (TeleVideo 910): the TVI910 vocabulary (ESC =, ESC ],
     * ESC G, ESC T, ESC Y, ^Z, ^H/^J/^K/^L) passes through untouched and UTF-8
     * is still degraded to 7-bit ASCII. ANSI CSI sequences are translated
     * instead of dropped: cursor moves become an absolute ESC = (row+32)(col+32)
     * using a tracked cursor model, ESC [ K becomes ESC T, ESC [ 0J becomes
     * ESC Y and ESC [ 2J becomes ^Z + home. The Freedom 100 has no ANSI
     * emulation, but neofetch, top, vim and other tools position text with
     * cursor moves; without this their layout falls to the left column.
     *
     * In this mode the newline/backspace policies are not applied: the native
     * terminal has its own control meanings (LF is index, ^K is up, ^L is
     * right) and the remote pty already sends CRLF for plain text. */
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

/* Passthrough (native terminal) states. The TeleVideo 910 has its own escape
 * vocabulary, and TERM=tvi910 programs (ncurses) use it directly:
 *
 *   ESC = row col   cursor address, bytes are value+32 (row 0 -> 0x20)
 *   ESC ] col       horizontal position (value+32)
 *   ESC G n         character attribute (one byte follows)
 *   ESC T           erase to end of line
 *   ESC Y           erase to end of screen
 *   ESC I           cursor backward tab
 *   ^Z              clear screen + home
 *   ^H ^J ^K ^L     left / down / up / right (ADM-3A style)
 *
 * Those pass through (with the cursor model kept in sync), while ANSI CSI
 * sequences are translated into the same primitives so hard-coded ANSI
 * programs also work. ESC ] is ambiguous with ANSI OSC, so up to four digits
 * are held until the next byte decides: ';' means OSC (e.g. OSC 0/1337/3008),
 * anything else means the digits were text after an hpa. */
typedef enum {
    TERM_PT_TEXT = 0,
    TERM_PT_ESC,
    TERM_PT_CSI,        /* ESC [ ... final: ANSI CSI, or TVI910 vpa */
    TERM_PT_CUP_ROW,    /* ESC = row: one address byte, then the column */
    TERM_PT_CUP_COL,
    TERM_PT_HPA,        /* ESC ] : numeric command digits, or one hpa byte */
    TERM_PT_ATTR,       /* ESC G : one attribute byte follows */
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

    /* Cursor model for the native passthrough. ANSI CSI moves are rewritten as
     * absolute ESC = addressing, so the model has to follow the TVI910 stream
     * itself: ESC =, ESC ] and the ADM-3A control characters all move it. */
    char pt_params[16];   /* CSI parameters since ESC [ */
    size_t pt_params_len;
    /* The first byte after ESC [ was 0x30..0x37: either an ANSI CSI parameter
     * digit or a TVI910 vpa address for rows 16..23. Stays true until the
     * sequence proves to be a real CSI or turns out to be vpa + text. */
    bool pt_csi_vpa_candidate;
    char pt_osc[5];       /* digits of a possible OSC command (0..4 chars) */
    uint8_t pt_osc_len;
    int pt_row;           /* 0-based cursor row in the emulation model */
    int pt_col;           /* 0-based cursor column */
    int pt_save_row;      /* DECSC save cursor (ESC 7): the F100 maps this to
                           * "send page", so save/restore is emulated here */
    int pt_save_col;

    /* Last-column wrap handling. The Freedom 100 wraps when a character lands
     * in the last column: the pending wrap fires on the next CR (moving to the
     * next row's first column), so the LF that follows must not advance again.
     * pt_wrap is set while a just-filled row still carries that pending wrap;
     * pt_drop_lf is the one-shot "drop the next LF" marker, kept across chunk
     * boundaries because a CRLF can split across SSH reads.
     *
     * The bottom row is special: firing a wrap there scrolls the physical
     * screen up one line. That scroll is exactly what the shell needs when a
     * command reaches the last column, but top pads every row to full width,
     * so its last row's wrap CR scrolls the whole display on some frames.
     * No character is ever dropped and no natural scroll is blocked: only a
     * wrap CR on the bottom row is held (pt_hold_cr) until the following bytes
     * decide. If the stream continues with ESC = (absolute addressing, the
     * full-screen frame reposition) the CR and its LF were a redundant frame
     * tail and are dropped; anything else emits the CR and the terminal
     * scrolls normally. States: 1 = CR held, 2 = CR+LF held, 3 = CR(+LF)+ESC
     * held, waiting for the byte that identifies ESC =. */
    bool pt_wrap;
    bool pt_drop_lf;
    uint8_t pt_hold_cr;

    /* Phantom-row state. top pads its process list to the full screen and,
     * when the last row lands on the bottom, addresses the row BELOW the
     * screen (ESC = row 24) to park/clear a phantom line, then steps it with
     * CR LF and erases it (ESC T). Clamped to the bottom row, that LF scrolls
     * the physical screen and the erase wipes the last process row - the
     * probabilistic one-line scroll. While an absolute address requested a
     * row past the bottom, the cursor is "off screen": CR/LF/ESC T/ESC Y
     * there have no valid target and are dropped until the app re-enters the
     * screen (an in-range address, a clear, or a real character write). The
     * shell/cat/more never address past the bottom, so they are untouched. */
    bool pt_past_bottom;

    /* Bottom-right cell hold. The Freedom 100 wraps immediately: writing the
     * last column of the bottom row scrolls the screen at once (it moves the
     * cursor to the next line to show where the next character goes). top's
     * last process row is padded to full width, so its bottom-right cell is
     * held until the following byte decides: an ESC T / ESC = (a full-screen
     * frame tail) means the cell is invisible padding and is dropped; anything
     * else emits it and the terminal scrolls normally (shell typing/output).
     * pt_hold_cell: 1 = cell held, 2 = cell + ESC held (identify the escape),
     * 3 = cell + CR held (the next byte decides: LF is a real newline, so the
     * cell is emitted and the line wraps; anything else is an in-place redraw
     * - a progress bar re-prints from column 0 - so the filler cell is
     * dropped and the bar redraws without scrolling). The hold survives SSH
     * chunk boundaries; ssh_session releases a stale hold after an idle gap
     * so a shell that pauses on the last column still shows its character. */
    uint8_t pt_hold_cell;
    uint8_t pt_hold_ch;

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

/* True while a bottom-right cell is held awaiting the next byte. */
bool vt100_hold_pending(const vt100_t *vt);

/* Emit a held bottom-right cell (the stream went idle, so it is real output,
 * not a full-screen frame tail). Called by the session after an idle gap. */
void vt100_release_hold(vt100_t *vt);

void vt100_get_stats(const vt100_t *vt, vt100_stats_t *out);

/* Unit tests: number of failed checks. */
int vt100_test_run(void);