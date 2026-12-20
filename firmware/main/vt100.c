#include "vt100.h"

#include <string.h>

void vt100_default_config(vt100_config_t *cfg)
{
    cfg->newline = VT100_NEWLINE_LF_TO_CRLF;
    cfg->backspace = VT100_BS_RAW;
    cfg->utf8 = VT100_UTF8_REPLACE;
    cfg->seven_bit = true;
    cfg->clear_on_alt_screen = true;
    cfg->passthrough = false;
}

/* -------------------------------------------------------------------------- */
/* Output                                                                     */
/* -------------------------------------------------------------------------- */

static void flush_out(vt100_t *vt)
{
    if (vt->out_len == 0) {
        return;
    }
    if (vt->write != NULL) {
        vt->write(vt->ctx, vt->out, vt->out_len);
    }
    vt->stats.bytes_out += (uint32_t)vt->out_len;
    vt->out_len = 0;
}

static void put(vt100_t *vt, char c)
{
    if (vt->out_len >= sizeof(vt->out)) {
        flush_out(vt);
    }
    vt->out[vt->out_len++] = c;
    vt->last_char = c;
}

static void put_str(vt100_t *vt, const char *text)
{
    while (*text != '\0') {
        put(vt, *text++);
    }
}

static void put_raw(vt100_t *vt, const char *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        put(vt, data[i]);
    }
}

static void put_uint(vt100_t *vt, unsigned value)
{
    char digits[11];
    int count = 0;
    if (value == 0) {
        put(vt, '0');
        return;
    }
    while (value > 0 && count < (int)sizeof(digits)) {
        digits[count++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (count > 0) {
        put(vt, digits[--count]);
    }
}

static size_t utf8_encode(uint32_t cp, char out[4])
{
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/* -------------------------------------------------------------------------- */
/* Text and character set                                                     */
/* -------------------------------------------------------------------------- */

static void newline(vt100_t *vt)
{
    if (vt->cfg.newline == VT100_NEWLINE_RAW) {
        put(vt, '\n');
        return;
    }
    /* LF_TO_CRLF and AUTO both avoid doubling an existing CR. */
    if (vt->last_char != '\r') {
        put(vt, '\r');
    }
    put(vt, '\n');
}

static void emit_invalid(vt100_t *vt)
{
    vt->stats.invalid_utf8++;
    if (vt->cfg.utf8 != VT100_UTF8_DROP) {
        put(vt, '?');
    }
}

static void emit_fallback(vt100_t *vt, uint32_t cp)
{
    switch (vt->cfg.utf8) {
    case VT100_UTF8_DROP:
        vt->stats.invalid_utf8++;
        return;
    case VT100_UTF8_RAW:
        if (!vt->cfg.seven_bit) {
            char bytes[4];
            size_t len = utf8_encode(cp, bytes);
            put_raw(vt, bytes, len);
            return;
        }
        /* 7-bit output cannot carry UTF-8. */
        vt->stats.invalid_utf8++;
        put(vt, '?');
        return;
    case VT100_UTF8_REPLACE:
    default:
        vt->stats.invalid_utf8++;
        put(vt, '?');
        return;
    }
}

static void handle_codepoint(vt100_t *vt, uint32_t cp)
{
    if (cp < 0x80) {
        put(vt, (char)cp);
        return;
    }

    /* Combining marks would break column alignment on a cell terminal. */
    if (cp >= 0x0300 && cp <= 0x036F) {
        vt->stats.invalid_utf8++;
        return;
    }

    const char *accent = charset_strip_accent(cp);
    if (accent != NULL) {
        put_str(vt, accent);
        return;
    }

    char dec = charset_dec_graphic(cp);
    if (dec != 0) {
        if (vt->cfg.passthrough) {
            /* The native TVI910 has no DEC Special Graphics; use ASCII. */
            char ascii = charset_ascii_graphic(cp);
            put(vt, ascii != 0 ? ascii : '?');
        } else if (!vt->g0_graphics) {
            put_str(vt, "\x1b(0");
            put(vt, dec);
            put_str(vt, "\x1b(B");
        } else {
            put(vt, dec);
        }
        return;
    }

    if (vt->cfg.passthrough) {
        char ascii = charset_ascii_graphic(cp);
        if (ascii != 0) {
            put(vt, ascii);
            return;
        }
    }

    emit_fallback(vt, cp);
}

/* The attached terminal is an 80x24 TVI910. The cursor model only needs to be
 * accurate enough to rewrite relative ANSI moves as absolute ESC = addressing;
 * ESC = itself is self-synchronising, so drift heals on every move. */
#define PT_COLS 80
#define PT_ROWS 24

static void pt_fire_wrap(vt100_t *vt);
static void passthrough_byte(vt100_t *vt, uint8_t byte);

static void handle_c0(vt100_t *vt, uint8_t byte)
{
    if (vt->cfg.passthrough) {
        /* Native TVI910 control set (ADM-3A style). Plain text arrives as CRLF
         * from the remote pty, so LF is left alone: full-screen tools use it as
         * "index" (down one row, same column), and expanding it to CRLF would
         * break their cursor tracking. The same goes for ^K/^L, which the 910
         * reads as cursor up/right, and ^Z, which clears the screen. */
        if (vt->pt_past_bottom && (byte == 0x0D || byte == 0x0A)) {
            /* Phantom-row newline (see pt_past_bottom): the app addressed a
             * row below the screen; stepping it would scroll the physical
             * display. Drop it - the frame repositions absolutely next. */
            return;
        }
        switch (byte) {
        case 0x08: /* BS: cursor left */
            if (vt->pt_col > 0) {
                vt->pt_col--;
            }
            vt->pt_wrap = false;
            break;
        case 0x09: /* HT */
            vt->pt_col = (vt->pt_col / 8 + 1) * 8;
            if (vt->pt_col >= PT_COLS) {
                vt->pt_col = PT_COLS - 1;
            }
            vt->pt_wrap = false;
            break;
        case 0x0A: /* LF: index, keeps the column */
            if (vt->pt_wrap) {
                /* A bare LF with a pending wrap fires it (rare: the pty turns
                 * LF into CR LF, so the CR below already fired it). */
                pt_fire_wrap(vt);
                break;
            }
            if (vt->pt_row + 1 < PT_ROWS) {
                vt->pt_row++;
            }
            /* A plain LF on the bottom row scrolls the physical screen: that
             * is ordinary scrollback (shell, cat, more) and passes through
             * untouched. Full-screen tools address absolutely instead. */
            vt->pt_wrap = false;
            break;
        case 0x0B: /* VT: TVI910 cursor up */
            if (vt->pt_row > 0) {
                vt->pt_row--;
                vt->pt_past_bottom = false; /* moved back onto the screen */
            }
            break;
        case 0x0C: /* FF: TVI910 cursor right */
            if (vt->pt_col + 1 < PT_COLS) {
                vt->pt_col++;
            }
            break;
        case 0x0D: /* CR */
            if (vt->pt_wrap) {
                if (vt->pt_row == PT_ROWS - 1) {
                    /* Firing the wrap on the bottom row scrolls the screen.
                     * Hold the CR (see pt_hold_cr): an ESC = right after the
                     * CRLF marks a full-screen frame tail and the scroll is
                     * redundant; anything else is real output and the CR is
                     * emitted, scrolling the way the shell expects. */
                    vt->pt_state = TERM_PT_TEXT;
                    vt->pt_hold_cr = 1;
                    return;
                }
                /* The last-column wrap is pending: this CR fires it, moving
                 * the cursor to the next row's first column. The LF that
                 * usually closes the row must then be dropped, or the row
                 * would advance twice (the top process list staggered one line
                 * apart). */
                pt_fire_wrap(vt);
                vt->pt_drop_lf = true;
                break;
            }
            vt->pt_col = 0;
            break;
        case 0x1A: /* ^Z: clear screen + home */
            vt->pt_row = 0;
            vt->pt_col = 0;
            vt->pt_wrap = false;
            vt->pt_drop_lf = false;
            vt->pt_hold_cr = 0;
            vt->pt_past_bottom = false;
            break;
        default:
            break;
        }
        put(vt, (char)byte);
        return;
    }

    switch (byte) {
    case 0x07: /* BEL */
        put(vt, '\a');
        break;
    case 0x08: /* BS */
        put(vt, vt->cfg.backspace == VT100_BS_BS_TO_DEL ? 0x7F : 0x08);
        break;
    case 0x09: /* HT */
        put(vt, '\t');
        break;
    case 0x0A: /* LF */
    case 0x0B: /* VT */
    case 0x0C: /* FF */
        newline(vt);
        break;
    case 0x0D: /* CR */
        put(vt, '\r');
        break;
    case 0x0E: /* SO */
    case 0x0F: /* SI */
        put(vt, (char)byte);
        break;
    default:
        vt->stats.controls_dropped++;
        break;
    }
}

/* -------------------------------------------------------------------------- */
/* SGR                                                                        */
/* -------------------------------------------------------------------------- */

static int parse_params(const char *params, size_t len, int *values, int max)
{
    int count = 0;
    int value = 0;
    bool seen = false;

    for (size_t i = 0; i < len; i++) {
        char c = params[i];
        if (c >= '0' && c <= '9') {
            value = value * 10 + (c - '0');
            if (value > 100000) {
                value = 100000;
            }
            seen = true;
        } else if (c == ';' || c == ':') {
            if (count < max) {
                values[count++] = seen ? value : 0;
            }
            value = 0;
            seen = false;
        } else {
            /* Intermediates or private markers do not belong in SGR. */
            return -1;
        }
    }
    if (count < max) {
        values[count++] = seen ? value : 0;
    }
    return count;
}

static bool sgr_supported(int value)
{
    switch (value) {
    case 0:  /* reset */
    case 1:  /* bold */
    case 4:  /* underline */
    case 5:  /* blink */
    case 7:  /* reverse */
    case 22: /* normal intensity */
    case 24: /* underline off */
    case 25: /* blink off */
    case 27: /* reverse off */
        return true;
    default:
        return false;
    }
}

static void handle_sgr(vt100_t *vt)
{
    int values[24];
    int count = parse_params(vt->params, vt->params_len, values, 24);
    if (count < 0) {
        vt->stats.dropped_sequences++;
        return;
    }

    int keep[24];
    int keep_count = 0;

    for (int i = 0; i < count; i++) {
        int value = values[i];

        if (value == 38 || value == 48) { /* extended colour */
            vt->stats.color_dropped++;
            if (i + 1 < count) {
                if (values[i + 1] == 5) {
                    i += 2;
                } else if (values[i + 1] == 2) {
                    i += 4;
                } else {
                    i += 1;
                }
            }
            continue;
        }
        if ((value >= 30 && value <= 37) || value == 39 ||
            (value >= 40 && value <= 47) || value == 49 ||
            (value >= 90 && value <= 97) || (value >= 100 && value <= 107)) {
            vt->stats.color_dropped++;
            continue;
        }
        if (sgr_supported(value)) {
            if (keep_count < 24) {
                keep[keep_count++] = value;
            }
        } else {
            vt->stats.dropped_sequences++;
        }
    }

    if (keep_count == 0) {
        if (count == 1 && values[0] == 0) {
            put_str(vt, "\x1b[0m");
        }
        return;
    }

    put_str(vt, "\x1b[");
    for (int i = 0; i < keep_count; i++) {
        if (i > 0) {
            put(vt, ';');
        }
        put_uint(vt, (unsigned)keep[i]);
    }
    put(vt, 'm');
}

/* -------------------------------------------------------------------------- */
/* Modes, sequences                                                           */
/* -------------------------------------------------------------------------- */

static void pass_through(vt100_t *vt, char final)
{
    put_str(vt, "\x1b[");
    put_raw(vt, vt->params, vt->params_len);
    put(vt, final);
}

static void handle_mode(vt100_t *vt, char final)
{
    bool private_mode = vt->params_len > 0 && vt->params[0] == '?';
    int values[12];
    int count = parse_params(private_mode ? vt->params + 1 : vt->params,
                             private_mode ? vt->params_len - 1 : vt->params_len,
                             values, 12);
    if (count <= 0) {
        vt->stats.dropped_sequences++;
        return;
    }

    if (private_mode) {
        for (int i = 0; i < count; i++) {
            int value = values[i];
            if (value == 1049 || value == 1047 || value == 47) {
                vt->stats.alt_screen_switches++;
                if (vt->cfg.clear_on_alt_screen) {
                    put_str(vt, "\x1b[2J\x1b[H");
                }
                return;
            }
        }
        vt->stats.dropped_sequences++;
        return;
    }

    /* Insert mode (4) and line feed/new line mode (20) are VT100 features. */
    for (int i = 0; i < count; i++) {
        if (values[i] != 4 && values[i] != 20) {
            vt->stats.dropped_sequences++;
            return;
        }
    }
    pass_through(vt, final);
}

static bool csi_passthrough_final(char final)
{
    switch (final) {
    case 'A': case 'B': case 'C': case 'D': case 'E': case 'F': case 'G':
    case 'H': case 'J': case 'K': case 'L': case 'M': case 'P': case 'S':
    case 'T': case 'X': case 'Z': case '`': case 'a': case 'd': case 'e':
    case 'f': case 'g': case 'r': case 's': case 'u':
        return true;
    case 'c': /* DA */
    case 'n': /* DSR */
        return true;
    default:
        return false;
    }
}

static void csi_dispatch(vt100_t *vt, char final)
{
    if (vt->params_overflow) {
        vt->stats.sequence_overflow++;
        return;
    }

    switch (final) {
    case 'm':
        handle_sgr(vt);
        break;
    case 'h':
    case 'l':
        handle_mode(vt, final);
        break;
    default:
        if (csi_passthrough_final(final)) {
            pass_through(vt, final);
        } else {
            vt->stats.dropped_sequences++;
        }
        break;
    }
}

/* -------------------------------------------------------------------------- */
/* String payloads (OSC / DCS / APC / PM)                                     */
/* -------------------------------------------------------------------------- */

static void string_begin(vt100_t *vt, vt100_state_t state)
{
    vt->state = state;
    vt->string_len = 0;
    vt->string_overflow = false;
}

static void string_end(vt100_t *vt)
{
    if (vt->string_overflow) {
        vt->stats.sequence_overflow++;
    }
    vt->state = VT100_STATE_GROUND;
}

/* -------------------------------------------------------------------------- */
/* Feed                                                                       */
/* -------------------------------------------------------------------------- */

static void ground_byte(vt100_t *vt, uint8_t byte);
static void passthrough_byte(vt100_t *vt, uint8_t byte);

static void esc_byte(vt100_t *vt, uint8_t byte)
{
    switch (byte) {
    case '[':
        vt->state = VT100_STATE_CSI;
        vt->params_len = 0;
        vt->params_overflow = false;
        break;
    case ']':
        string_begin(vt, VT100_STATE_OSC);
        break;
    case 'P': /* DCS */
    case 'X': /* SOS */
    case '^': /* PM */
    case '_': /* APC */
        string_begin(vt, VT100_STATE_STRING);
        break;
    case '(':
        vt->state = VT100_STATE_ESC_CHARSET;
        vt->charset_g1 = false;
        break;
    case ')':
        vt->state = VT100_STATE_ESC_CHARSET;
        vt->charset_g1 = true;
        break;
    case '#':
        vt->state = VT100_STATE_ESC_HASH;
        break;
    case 0x1B:
        break; /* stay in ESC state */
    case '7': case '8': case 'D': case 'E': case 'M': case 'H':
    case '=': case '>': case 'c':
        put(vt, 0x1B);
        put(vt, (char)byte);
        vt->state = VT100_STATE_GROUND;
        break;
    default:
        vt->stats.dropped_sequences++;
        vt->state = VT100_STATE_GROUND;
        break;
    }
}

static void charset_byte(vt100_t *vt, uint8_t byte)
{
    if (byte == '0' || byte == 'B') {
        if (!vt->charset_g1) {
            vt->g0_graphics = (byte == '0');
        }
        put(vt, 0x1B);
        put(vt, vt->charset_g1 ? ')' : '(');
        put(vt, (char)byte);
    } else {
        vt->stats.dropped_sequences++;
    }
    vt->state = VT100_STATE_GROUND;
}

static void csi_byte(vt100_t *vt, uint8_t byte)
{
    if (byte >= 0x30 && byte <= 0x3F) {
        if (vt->params_len < sizeof(vt->params) - 1) {
            vt->params[vt->params_len++] = (char)byte;
        } else {
            vt->params_overflow = true;
        }
        return;
    }

    if (byte >= 0x20 && byte <= 0x2F) {
        if (vt->params_len < sizeof(vt->params) - 1) {
            vt->params[vt->params_len++] = (char)byte;
        } else {
            vt->params_overflow = true;
        }
        return;
    }

    if (byte >= 0x40 && byte <= 0x7E) {
        csi_dispatch(vt, (char)byte);
        vt->state = VT100_STATE_GROUND;
        return;
    }

    /* Anything else aborts the sequence. */
    vt->stats.dropped_sequences++;
    vt->state = VT100_STATE_GROUND;
}

static void string_byte(vt100_t *vt, uint8_t byte)
{
    if (byte == 0x1B) {
        vt->state = VT100_STATE_STRING_ESC;
        return;
    }
    if (byte == 0x9C) { /* 8-bit ST */
        string_end(vt);
        return;
    }
    if (vt->state == VT100_STATE_OSC && byte == 0x07) { /* BEL terminates OSC */
        string_end(vt);
        return;
    }

    if (vt->string_len < VT100_SEQUENCE_LIMIT) {
        vt->string_len++;
    } else if (!vt->string_overflow) {
        vt->string_overflow = true;
    }
}

static void utf8_byte(vt100_t *vt, uint8_t byte)
{
    uint32_t cp = 0;
    int result = utf8_decode_push(&vt->utf8_dec, byte, &cp);
    if (result == 1) {
        handle_codepoint(vt, cp);
    } else if (result < 0) {
        emit_invalid(vt);
        if (vt->utf8_dec.has_replay) {
            uint8_t replay = vt->utf8_dec.replay;
            vt->utf8_dec.has_replay = false;
            /* The byte was consumed by the failed sequence: process it again. */
            if (replay == 0x1B) {
                if (vt->cfg.passthrough) {
                    passthrough_byte(vt, 0x1B);
                } else {
                    vt->state = VT100_STATE_ESC;
                }
            } else if (replay < 0x20) {
                handle_c0(vt, replay);
            } else if (replay == 0x7F) {
                put(vt, vt->cfg.backspace == VT100_BS_DEL_TO_BS ? 0x08 : 0x7F);
            } else {
                put(vt, (char)replay);
            }
        }
    }
}

static void ground_byte(vt100_t *vt, uint8_t byte)
{
    if (byte == 0x1B) {
        if (vt->cfg.passthrough) {
            passthrough_byte(vt, 0x1B);
            return;
        }
        vt->state = VT100_STATE_ESC;
        return;
    }

    /* A sequence in progress consumes whatever comes next, even ASCII: that is
     * how a truncated sequence followed by text is detected. */
    if (vt->utf8_dec.len > 0) {
        utf8_byte(vt, byte);
        return;
    }

    if (byte >= 0x80) {
        /* 8-bit C1 sequences are recognised only when no UTF-8 sequence is in
         * progress: 0x80..0x9F are also valid continuation bytes. The native
         * profile leaves the stream alone, so C1 bytes are treated as invalid
         * UTF-8 and become the fallback character. */
        if (!vt->cfg.passthrough) {
            switch (byte) {
            case 0x9B:
                vt->state = VT100_STATE_CSI;
                vt->params_len = 0;
                vt->params_overflow = false;
                return;
            case 0x9D:
                string_begin(vt, VT100_STATE_OSC);
                return;
            case 0x90:
                string_begin(vt, VT100_STATE_STRING);
                return;
            case 0x9C:
                return; /* stray ST */
            default:
                break;
            }

            if (byte <= 0x9F) { /* other C1 controls */
                vt->stats.controls_dropped++;
                return;
            }
        }

        utf8_byte(vt, byte);
        return;
    }

    if (byte < 0x20) {
        handle_c0(vt, byte);
        return;
    }
    if (byte == 0x7F) {
        put(vt, vt->cfg.backspace == VT100_BS_DEL_TO_BS ? 0x08 : 0x7F);
        return;
    }
    put(vt, (char)byte);
}

/* -------------------------------------------------------------------------- */
/* Native (TeleVideo 910) passthrough with CSI translation                    */
/* -------------------------------------------------------------------------- */

static void pt_clamp(int *row, int *col)
{
    if (*row < 0) {
        *row = 0;
    } else if (*row >= PT_ROWS) {
        *row = PT_ROWS - 1;
    }
    if (*col < 0) {
        *col = 0;
    } else if (*col >= PT_COLS) {
        *col = PT_COLS - 1;
    }
}

/* TVI910 addresses are value+32, but the terminfo 'home' capability sends
 * ESC = 0x01 0x01 (below the printable range). Treat anything under 0x20 as
 * zero so that home becomes ESC = space space, which the emulation accepts. */
static int pt_addr_value(uint8_t byte)
{
    return byte < 0x20 ? 0 : (int)byte - 32;
}

static uint8_t pt_addr_byte(int value, int max)
{
    if (value < 0) {
        value = 0;
    } else if (value > max) {
        value = max;
    }
    return (uint8_t)(value + 32);
}

static void pt_emit_cup(vt100_t *vt, int row, int col)
{
    /* An absolute address below the screen parks the cursor on a phantom row
     * (top's frame tail); remember it so the following stepping is dropped. */
    vt->pt_past_bottom = (row >= PT_ROWS);
    pt_clamp(&row, &col);
    vt->pt_row = row;
    vt->pt_col = col;
    vt->pt_wrap = false; /* an absolute address cancels any pending wrap */
    put(vt, 0x1B);
    put(vt, '=');
    put(vt, (char)pt_addr_byte(row, PT_ROWS - 1));
    put(vt, (char)pt_addr_byte(col, PT_COLS - 1));
}

static void pt_emit_hpa(vt100_t *vt, int col)
{
    if (col < 0) {
        col = 0;
    } else if (col >= PT_COLS) {
        col = PT_COLS - 1;
    }
    vt->pt_col = col;
    vt->pt_wrap = false;
    put(vt, 0x1B);
    put(vt, ']');
    put(vt, (char)pt_addr_byte(col, PT_COLS - 1));
}

/* One text cell is about to be written at column pt_col. A character placed
 * in the last column (index PT_COLS-1) leaves the 910's wrap pending: the
 * next CR or character fires it, moving to the next row's first column. The
 * column stays at the last cell until then, so mid-line continuation and
 * CRLF after a full-width row both resolve to exactly the terminal's moves. */
static void pt_advance(vt100_t *vt)
{
    if (vt->pt_col + 1 < PT_COLS) {
        vt->pt_col++;
    } else {
        vt->pt_wrap = true;
    }
}

/* Resolve a pending last-column wrap: advance one row, column 0. A whole row
 * was written up to the last column, so the wrap is fired by the CR that
 * closes the line (or by the next written character in the middle of a long
 * line). On the bottom row there is nowhere to advance: the terminal scrolls
 * instead, and the model stays on the bottom row. */
static void pt_fire_wrap(vt100_t *vt)
{
    vt->pt_wrap = false;
    if (vt->pt_row + 1 < PT_ROWS) {
        vt->pt_row++;
    } else {
        vt->pt_row = PT_ROWS - 1;
    }
    vt->pt_col = 0;
}

/* Write the held bottom-right cell directly (bypassing the hold intercept):
 * the decision went against dropping it, so it is real output and the
 * terminal scrolls as it lands in the last column. */
static void pt_write_held(vt100_t *vt)
{
    vt->pt_past_bottom = false;
    if (vt->pt_wrap) {
        pt_fire_wrap(vt);
    }
    pt_advance(vt);
    ground_byte(vt, vt->pt_hold_ch);
}

/* Emit a held bottom-right cell because no frame tail followed (idle gap or
 * end of stream): it is real output, so the terminal scrolls normally. A cell
 * + CR with no deciding byte means the stream stalled on an in-place redraw:
 * the filler cell is dropped and the cursor returns to column 0. */
static void pt_release_cell(vt100_t *vt)
{
    uint8_t state = vt->pt_hold_cell;
    if (state == 0) {
        return;
    }
    vt->pt_hold_cell = 0;
    if (state == 3) {
        vt->pt_col = 0;
        put(vt, '\r');
        return;
    }
    pt_write_held(vt);
    if (state == 2) {
        put(vt, 0x1B); /* the ESC already seen; its byte follows later */
        vt->pt_state = TERM_PT_ESC;
    }
}

/* Returns the number of values parsed, or -1 when the parameter string
 * contains private markers or intermediates (not a cursor sequence we should
 * translate). \e[9999999D is a common "go to far left" trick from full-screen
 * tools, so large values are allowed. */
static int pt_parse_params(const char *p, size_t len, int *values, int max)
{
    int count = 0;
    int value = 0;
    bool seen = false;

    for (size_t i = 0; i < len; i++) {
        char c = p[i];
        if (c >= '0' && c <= '9') {
            value = value * 10 + (c - '0');
            if (value > 99999) {
                value = 99999;
            }
            seen = true;
        } else if (c == ';') {
            if (count < max) {
                values[count++] = seen ? value : 0;
            }
            value = 0;
            seen = false;
        } else {
            return -1; /* '?', '>', '!', intermediates, ... */
        }
    }
    if (count < max) {
        values[count++] = seen ? value : 0;
    }
    return count;
}

static void pt_csi_dispatch(vt100_t *vt, char final)
{
    int values[4];
    int n = pt_parse_params(vt->pt_params, vt->pt_params_len, values, 4);
    if (n < 0) {
        return; /* private modes, queries, ...: consumed and dropped */
    }

    switch (final) {
    case 'A': /* CUU cursor up */
        pt_emit_cup(vt, vt->pt_row - (n >= 1 ? values[0] : 1), vt->pt_col);
        break;
    case 'B': /* CUD cursor down */
        pt_emit_cup(vt, vt->pt_row + (n >= 1 ? values[0] : 1), vt->pt_col);
        break;
    case 'C': /* CUF cursor forward */
        pt_emit_cup(vt, vt->pt_row, vt->pt_col + (n >= 1 ? values[0] : 1));
        break;
    case 'D': /* CUB cursor backward */
        pt_emit_cup(vt, vt->pt_row, vt->pt_col - (n >= 1 ? values[0] : 1));
        break;
    case 'G': /* CHA cursor to column n (1-based) */
        pt_emit_cup(vt, vt->pt_row, (n >= 1 ? values[0] : 1) - 1);
        break;
    case 'd': /* VPA cursor to row n (1-based) */
        pt_emit_cup(vt, (n >= 1 ? values[0] : 1) - 1, vt->pt_col);
        break;
    case 'H': /* CUP cursor to row;col (1-based) */
    case 'f': /* HVP */
        pt_emit_cup(vt, (n >= 1 ? values[0] : 1) - 1,
                    (n >= 2 ? values[1] : 1) - 1);
        break;
    case 'K': /* EL: the TVI910 knows ESC T */
        if (values[0] == 2) {
            /* Erase the whole line: home first, then clear to the end. */
            pt_emit_cup(vt, vt->pt_row, 0);
            put_str(vt, "\x1bT");
        } else if (values[0] != 1) {
            put_str(vt, "\x1bT"); /* 0K and the default: to end of line */
        }
        break;
    case 'J': /* ED */
        if (values[0] == 2) {
            put(vt, '\x1a'); /* clear screen */
            pt_emit_cup(vt, 0, 0);
        } else if (values[0] == 0) {
            put_str(vt, "\x1bY"); /* erase to end of screen */
        }
        /* 1J (erase above) has no cheap equivalent: drop it. */
        break;
    case 'm': /* SGR: dropped - the Freedom 100 does not process ESC G */
        /* Reverse video was translated to ESC G4/G0, but the Freedom 100
         * treats ESC G as an unknown sequence and prints the following byte
         * as a stray character (apt's summary showed a literal '0' where the
         * terminfo reset had been). Attributes are unusable on this unit, so
         * they are consumed and dropped exactly like colours. */
        break;
    default:
        break; /* modes, queries, etc.: consume and drop */
    }
}

/* The first byte after ESC [ was in '0'..'7' (TVI910 vpa rows 16..23, which
 * collide with ANSI CSI parameter digits), and the bytes that followed cannot
 * be a CSI (a control byte arrived, or a space/punctuation intermediate after
 * the address). Emit the pending ESC [ <addr> as the native vpa it is, replay
 * any bytes buffered after the address as the text they are, and leave the
 * state in TEXT so the caller processes the deciding byte normally. */
static void pt_csi_vpa_fallback(vt100_t *vt)
{
    uint8_t addr = (uint8_t)vt->pt_params[0];
    int row = pt_addr_value(addr);
    vt->pt_past_bottom = (row >= PT_ROWS);
    if (row >= PT_ROWS) {
        row = PT_ROWS - 1;
    }
    vt->pt_row = row;
    vt->pt_wrap = false;
    vt->pt_csi_vpa_candidate = false;
    vt->pt_state = TERM_PT_TEXT;
    put(vt, 0x1B);
    put(vt, '[');
    put(vt, (char)pt_addr_byte(row, PT_ROWS - 1));

    size_t buffered = vt->pt_params_len;
    vt->pt_params_len = 0;
    for (size_t i = 1; i < buffered; i++) {
        passthrough_byte(vt, (uint8_t)vt->pt_params[i]);
    }
}

static void pt_csi_byte(vt100_t *vt, uint8_t byte)
{
    /* ESC [ is also the TVI910 vpa capability: ESC [ (row+32). Rows 0..15 use
     * bytes 0x20..0x2F, which cannot start an ANSI CSI; rows 16..23 use
     * '0'..'7', which look like CSI parameter digits and are resolved below
     * from what follows the address byte. */
    if (vt->pt_params_len == 0 && byte >= 0x20 && byte <= 0x2F) {
        int row = pt_addr_value(byte);
        vt->pt_past_bottom = (row >= PT_ROWS);
        if (row >= PT_ROWS) {
            row = PT_ROWS - 1;
        }
        vt->pt_row = row;
        vt->pt_wrap = false;
        put(vt, 0x1B);
        put(vt, '[');
        put(vt, (char)pt_addr_byte(row, PT_ROWS - 1));
        vt->pt_state = TERM_PT_TEXT;
        return;
    }
    if (byte >= 0x20 && byte <= 0x3F) {
        if (vt->pt_csi_vpa_candidate && byte <= 0x2F) {
            /* TVI910 vpa is complete after its single address byte, so a
             * space or punctuation here is the text that followed the vpa
             * (rows 16..23 pads lines with spaces, as in curses redraws),
             * not a CSI intermediate. */
            pt_csi_vpa_fallback(vt);
            passthrough_byte(vt, byte);
            return;
        }
        if (vt->pt_params_len == 0 && byte >= 0x30 && byte <= 0x37) {
            vt->pt_csi_vpa_candidate = true;
        }
        if (vt->pt_params_len + 1 < sizeof(vt->pt_params)) {
            vt->pt_params[vt->pt_params_len++] = (char)byte;
            vt->pt_params[vt->pt_params_len] = '\0';
        } else {
            /* Too long for a one-byte vpa address: a real CSI sequence. */
            vt->pt_csi_vpa_candidate = false;
        }
        return;
    }
    if (byte >= 0x40 && byte <= 0x7E) {
        vt->pt_csi_vpa_candidate = false;
        pt_csi_dispatch(vt, (char)byte);
        vt->pt_state = TERM_PT_TEXT;
        return;
    }
    /* Anything else aborts the sequence. */
    if (vt->pt_csi_vpa_candidate) {
        pt_csi_vpa_fallback(vt);
        passthrough_byte(vt, byte);
        return;
    }
    vt->pt_csi_vpa_candidate = false;
    vt->pt_state = TERM_PT_TEXT;
}

/* Native (TeleVideo 910) stream. TERM=tvi910 programs (ncurses top, vim, ...)
 * speak the 910's own vocabulary, so it passes through untouched while the
 * cursor model follows it. Hard-coded ANSI programs are translated:
 *   - cursor moves become an absolute ESC = (row+32)(col+32)
 *   - ESC [ K becomes ESC T (2K homes first), ESC [ 0J becomes ESC Y,
 *     ESC [ 2J becomes ^Z + home
 *   - SGR and native ESC G attributes are dropped (the Freedom 100 displays
 *     ESC G's trailing byte as a stray character), colours are dropped
 *   - DECSC/DECRC (ESC 7/8, used by apt's progress bar and any hardcoded
 *     VT100 app) are emulated with the local cursor model: the F100 maps
 *     ESC 7 to a screen "send page" and would re-print the whole screen
 *   - private modes, queries, and OSC/DCS/APC/PM payloads are consumed */
static void passthrough_byte(vt100_t *vt, uint8_t byte)
{
    if (vt->pt_hold_cell == 3) {
        /* Held cell + CR: a bare CR is an in-place redraw (a progress bar
         * re-prints from column 0), so the held cell was the line's full-width
         * filler - drop it, replay the CR (back to column 0), no scroll. A
         * real CRLF (the pty newline: shell Enter after a full-width command,
         * cat/more scrollback) is a genuine line break: emit the cell and let
         * the wrap fire, exactly as before. */
        if (byte == 0x0A) {
            vt->pt_hold_cell = 0;
            pt_write_held(vt);
            passthrough_byte(vt, 0x0D);
            passthrough_byte(vt, 0x0A);
        } else {
            vt->pt_hold_cell = 0;
            passthrough_byte(vt, 0x0D); /* the CR we consumed */
            passthrough_byte(vt, byte);
        }
        return;
    }
    if (vt->pt_hold_cell != 0) {
        /* The bottom-right cell is held (see the TEXT intercept): writing it
         * scrolls the Freedom 100 immediately. Decide from what follows. */
        if (vt->pt_hold_cell == 1) {
            if (byte == 0x1B) {
                vt->pt_hold_cell = 2; /* ESC seen; identify it next byte */
                return;
            }
            if (byte == 0x0D) {
                vt->pt_hold_cell = 3; /* CR seen; LF decides newline-vs-redraw */
                return;
            }
            /* Real output (shell typing/scrollback): emit the cell, scroll. */
            vt->pt_hold_cell = 0;
            pt_write_held(vt);
            passthrough_byte(vt, byte);
            return;
        }
        /* state 2: ESC seen after the held cell */
        if (byte == 'T' || byte == '=') {
            /* ESC T / ESC = : a full-screen frame tail. The cell is invisible
             * padding - drop it (no scroll) and process the escape. The model
             * stays at the last column with no pending wrap. */
            vt->pt_hold_cell = 0;
            vt->pt_state = TERM_PT_ESC;
            passthrough_byte(vt, byte);
            return;
        }
        /* Some other escape (e.g. colour): real output, emit the cell. */
        vt->pt_hold_cell = 0;
        pt_write_held(vt);
        vt->pt_state = TERM_PT_ESC;
        passthrough_byte(vt, byte);
        return;
    }

    /* One-shot newline drop after a last-column wrap CR (set in handle_c0):
     * the wrap moved the cursor to the next row already, so the LF that closes
     * the row must not advance it again. The marker survives chunk boundaries,
     * since a CRLF can split across SSH reads; the immediate LF is swallowed
     * and anything else passes through untouched. */
    if (vt->pt_drop_lf) {
        vt->pt_drop_lf = false;
        if (byte == 0x0A) {
            return;
        }
    }

    if (vt->pt_hold_cr != 0) {
        /* A wrap CR on the bottom row is held (see handle_c0). Decide from the
         * bytes that follow: CR LF ESC = is a full-screen frame tail (top
         * homes right after its last row) - the scroll would be redundant, so
         * drop the CR; the LF partner was already swallowed. Anything else is
         * real output: emit the CR, which fires the wrap and scrolls the
         * screen exactly as the shell/cat/more need. */
        uint8_t hold = vt->pt_hold_cr;
        if (hold == 1 && byte == 0x0A) {
            vt->pt_hold_cr = 2; /* swallow the CRLF partner, keep holding */
            return;
        }
        if (hold < 3 && byte == 0x1B) {
            vt->pt_hold_cr = 3; /* ESC seen; the next byte identifies it */
            return;
        }
        if (hold == 3 && byte == '=') {
            /* ESC = absolute address: the frame repositions itself, so the
             * held newline is dropped. The pending wrap stays in the model
             * until the address completes (ESC = cancels it, like the 910). */
            vt->pt_hold_cr = 0;
            vt->pt_state = TERM_PT_ESC;
            passthrough_byte(vt, byte);
            return;
        }
        vt->pt_hold_cr = 0;
        pt_fire_wrap(vt); /* bottom row: stays put, column 0 */
        put(vt, '\r');
        if (hold == 3) {
            vt->pt_state = TERM_PT_ESC; /* the ESC already seen */
        }
        passthrough_byte(vt, byte);
        return;
    }

    switch (vt->pt_state) {
    case TERM_PT_TEXT:
        if (byte == 0x1B) {
            vt->pt_state = TERM_PT_ESC;
            return;
        }
        /* Track the cursor the way the terminal will see the stream. Control
         * characters are modelled in handle_c0 (they keep their native
         * meanings); printable cells advance the column here. A character in
         * the last column leaves a wrap pending on the 910: the next CR walks
         * to the following row, so the CRLF handling in handle_c0 must drop
         * the LF after it. Every character is written, on every row: a long
         * shell line wrapping at the bottom must scroll, not lose cells. */
        if (byte >= 0x20 && byte < 0x7F && vt->utf8_dec.len == 0) {
            if (vt->pt_row == PT_ROWS - 1 && vt->pt_col == PT_COLS - 1 &&
                !vt->pt_wrap) {
                /* About to write the bottom-right cell, which scrolls the
                 * Freedom 100 immediately. Hold it until the next byte shows
                 * whether it is top's frame-tail padding (drop) or real shell
                 * output (emit). See pt_hold_cell. */
                vt->pt_hold_cell = 1;
                vt->pt_hold_ch = byte;
                return;
            }
            vt->pt_past_bottom = false; /* real content: back on the screen */
            if (vt->pt_wrap) {
                pt_fire_wrap(vt); /* long line continues past the wrap */
            }
            pt_advance(vt);
        }
        ground_byte(vt, byte);
        return;

    case TERM_PT_ESC:
        switch (byte) {
        case '[':
            vt->pt_params_len = 0;
            vt->pt_csi_vpa_candidate = false;
            vt->pt_state = TERM_PT_CSI;
            return;
        case '=': /* cursor address: row byte, then column byte */
            vt->pt_state = TERM_PT_CUP_ROW;
            return;
        case '7': /* DECSC save cursor: the Freedom 100 maps ESC 7 to "send
                   * page" (it transmits the whole screen, which the ssh
                   * channel echoes back - apt's frontend progress bar doubled
                   * every line). Remember the position and emit nothing;
                   * ESC 8 replays it as an absolute ESC = address. */
            vt->pt_save_row = vt->pt_row;
            vt->pt_save_col = vt->pt_col;
            vt->pt_state = TERM_PT_TEXT;
            return;
        case '8': /* DECRC restore cursor: back to the last ESC 7 spot. */
            {
                int r = vt->pt_save_row;
                int c = vt->pt_save_col;
                if (r < 0) {
                    r = 0;
                } else if (r >= PT_ROWS) {
                    r = PT_ROWS - 1;
                }
                if (c < 0) {
                    c = 0;
                } else if (c >= PT_COLS) {
                    c = PT_COLS - 1;
                }
                if (r != vt->pt_row || c != vt->pt_col || vt->pt_wrap) {
                    /* The restore moves the cursor (or a pending wrap has to
                     * be cleared): replay it as an absolute ESC = address. A
                     * save immediately followed by a restore in place emits
                     * nothing. */
                    pt_emit_cup(vt, r, c);
                }
                vt->pt_state = TERM_PT_TEXT;
            }
            return;
        case ']': /* horizontal position, or an ANSI OSC */
            vt->pt_state = TERM_PT_HPA;
            return;
        case 'G': /* character attribute (ESC G <byte>): not supported */
            /* The Freedom 100 does not process ESC G attribute sequences; it
             * prints the trailing byte as a stray character (apt's summary
             * showed a literal '0' from a terminfo ESC G 0 reset). Consume
             * both bytes so standout from tvi910 terminfo programs stays
             * invisible instead of littering the screen. */
            vt->pt_state = TERM_PT_ATTR; /* consume the attribute byte */
            return;
        case 'P': /* DCS */
        case 'X': /* SOS */
        case '^': /* PM */
        case '_': /* APC */
            vt->pt_state = TERM_PT_DCS;
            return;
        case 'I': /* cbt: cursor backward tab */
            if (vt->pt_col > 0) {
                vt->pt_col = ((vt->pt_col - 1) / 8) * 8;
            }
            vt->pt_wrap = false;
            put(vt, 0x1B);
            put(vt, (char)byte);
            vt->pt_state = TERM_PT_TEXT;
            return;
        case 'T': /* el: erase to end of line */
            if (vt->pt_past_bottom) {
                /* Erasing the phantom row would wipe the real bottom row. */
                vt->pt_state = TERM_PT_TEXT;
                return;
            }
            if (vt->pt_wrap && vt->pt_row == PT_ROWS - 1) {
                /* ESC T fires the 910's pending wrap; on the bottom row that
                 * scrolls the physical screen. top pads its last process row
                 * to full width and follows it with ESC T, so every redraw of
                 * a full bottom row scrolled the display one line. The erase
                 * only covers the trailing padding cell, so drop it and leave
                 * the wrap pending - the frame's ESC = home clears it. Shell
                 * typing wraps on the next character, not on ESC T, so it is
                 * unaffected. */
                vt->pt_state = TERM_PT_TEXT;
                return;
            }
            put(vt, 0x1B);
            put(vt, 'T');
            vt->pt_state = TERM_PT_TEXT;
            return;
        case 'Y': /* ed: erase to end of screen */
            if (vt->pt_past_bottom) {
                vt->pt_state = TERM_PT_TEXT;
                return;
            }
            put(vt, 0x1B);
            put(vt, 'Y');
            vt->pt_state = TERM_PT_TEXT;
            return;
        default:
            /* TVI910 sequences are ESC + one byte (ESC T, ESC Y, ESC E, ...).
             * Emit both; the bytes that follow are ordinary text. */
            put(vt, 0x1B);
            if (byte == 0x1B) {
                vt->pt_state = TERM_PT_ESC;
            } else {
                vt->pt_state = TERM_PT_TEXT;
                put(vt, (char)byte);
            }
            return;
        }

    case TERM_PT_CSI:
        pt_csi_byte(vt, byte);
        return;

    case TERM_PT_CUP_ROW:
    {
        int row = pt_addr_value(byte);
        vt->pt_past_bottom = (row >= PT_ROWS);
        if (row >= PT_ROWS) {
            row = PT_ROWS - 1;
        }
        vt->pt_row = row;
        put(vt, 0x1B);
        put(vt, '=');
        put(vt, (char)pt_addr_byte(row, PT_ROWS - 1));
        vt->pt_state = TERM_PT_CUP_COL;
        return;
    }

    case TERM_PT_CUP_COL:
    {
        int col = pt_addr_value(byte);
        if (col >= PT_COLS) {
            col = PT_COLS - 1;
        }
        vt->pt_col = col;
        vt->pt_wrap = false;
        put(vt, (char)pt_addr_byte(col, PT_COLS - 1));
        vt->pt_state = TERM_PT_TEXT;
        return;
    }

    case TERM_PT_HPA:
        if (byte >= '0' && byte <= '9' &&
            vt->pt_osc_len < sizeof(vt->pt_osc) - 1) {
            vt->pt_osc[vt->pt_osc_len++] = (char)byte;
            return;
        }
        if (byte == ';' && vt->pt_osc_len > 0) {
            /* ANSI OSC: 0/7/8/133/1337/3008/... consume to BEL or ESC \. */
            vt->pt_osc_len = 0;
            vt->pt_state = TERM_PT_OSC;
            return;
        }
        if (vt->pt_osc_len == 0) {
            /* Not an OSC: ESC ] is the 910's horizontal position. */
            pt_emit_hpa(vt, pt_addr_value(byte));
            vt->pt_state = TERM_PT_TEXT;
            return;
        }
        {
            /* The held digits were text that followed an hpa; the first digit
             * was the column address. Emit the hpa, then replay the rest. */
            uint8_t first = (uint8_t)vt->pt_osc[0];
            uint8_t saved[sizeof(vt->pt_osc)];
            uint8_t saved_len = (uint8_t)(vt->pt_osc_len - 1);
            memcpy(saved, vt->pt_osc + 1, saved_len);
            vt->pt_osc_len = 0;
            pt_emit_hpa(vt, pt_addr_value(first));
            vt->pt_state = TERM_PT_TEXT;
            for (uint8_t i = 0; i < saved_len; i++) {
                passthrough_byte(vt, saved[i]);
            }
            passthrough_byte(vt, byte);
        }
        return;

    case TERM_PT_ATTR:
        /* The attribute byte is dropped with the ESC G that preceded it. */
        vt->pt_state = TERM_PT_TEXT;
        return;

    case TERM_PT_OSC:
        if (byte == 0x1B) {
            vt->pt_state = TERM_PT_STRING_ESC;
        } else if (byte == 0x07) { /* BEL terminates OSC */
            vt->pt_state = TERM_PT_TEXT;
        }
        return;

    case TERM_PT_DCS:
        if (byte == 0x1B) {
            vt->pt_state = TERM_PT_STRING_ESC;
        }
        return;

    case TERM_PT_STRING_ESC:
        vt->pt_state = (byte == '\\') ? TERM_PT_TEXT : TERM_PT_STRING_ESC;
        /* An ESC inside a payload that is not ESC \ stays inside the payload:
         * the string continues, so there is nothing else to do here. */
        return;

    default:
        vt->pt_state = TERM_PT_TEXT;
        return;
    }
}

void vt100_feed(vt100_t *vt, const void *data, size_t len)
{
    const uint8_t *bytes = (const uint8_t *)data;

    vt->stats.bytes_in += (uint32_t)len;

    if (vt->cfg.passthrough) {
        for (size_t i = 0; i < len; i++) {
            passthrough_byte(vt, bytes[i]);
        }
        flush_out(vt);
        return;
    }

    for (size_t i = 0; i < len; i++) {
        uint8_t byte = bytes[i];

        switch (vt->state) {
        case VT100_STATE_GROUND:
            ground_byte(vt, byte);
            break;
        case VT100_STATE_ESC:
            esc_byte(vt, byte);
            break;
        case VT100_STATE_ESC_CHARSET:
            charset_byte(vt, byte);
            break;
        case VT100_STATE_ESC_HASH:
            vt->stats.dropped_sequences++;
            vt->state = VT100_STATE_GROUND;
            break;
        case VT100_STATE_CSI:
            csi_byte(vt, byte);
            break;
        case VT100_STATE_OSC:
        case VT100_STATE_STRING:
            string_byte(vt, byte);
            break;
        case VT100_STATE_STRING_ESC:
            if (byte == '\\') {
                string_end(vt);
            } else {
                /* Not a terminator: end the payload and process the byte. */
                string_end(vt);
                ground_byte(vt, byte);
            }
            break;
        default:
            vt->state = VT100_STATE_GROUND;
            break;
        }
    }

    flush_out(vt);
}

void vt100_flush(vt100_t *vt)
{
    if (utf8_decoder_pending(&vt->utf8_dec)) {
        utf8_decoder_reset(&vt->utf8_dec);
        emit_invalid(vt);
    }
    if (vt->cfg.passthrough) {
        /* Drop whatever a truncated ANSI sequence left behind. */
        vt->pt_state = TERM_PT_TEXT;
        vt->pt_osc_len = 0;
        vt->pt_csi_vpa_candidate = false;
        if (vt->pt_hold_cr != 0) {
            /* Stream ended while a bottom-row wrap CR was held: no frame tail
             * can follow, so emit it rather than lose the newline. */
            vt->pt_hold_cr = 0;
            pt_fire_wrap(vt);
            put(vt, '\r');
        }
        pt_release_cell(vt);
    }
    flush_out(vt);
}

bool vt100_hold_pending(const vt100_t *vt)
{
    return vt->cfg.passthrough && vt->pt_hold_cell != 0;
}

void vt100_release_hold(vt100_t *vt)
{
    if (vt->cfg.passthrough) {
        pt_release_cell(vt);
        flush_out(vt);
    }
}

void vt100_init(vt100_t *vt, const vt100_config_t *cfg, vt100_write_fn write,
                void *ctx)
{
    memset(vt, 0, sizeof(*vt));
    if (cfg != NULL) {
        vt->cfg = *cfg;
    } else {
        vt100_default_config(&vt->cfg);
    }
    vt->write = write;
    vt->ctx = ctx;
    vt->state = VT100_STATE_GROUND;
    vt->pt_state = TERM_PT_TEXT;
    vt->pt_params_len = 0;
    vt->pt_osc_len = 0;
    vt->pt_row = 0;
    vt->pt_col = 0;
    utf8_decoder_reset(&vt->utf8_dec);
}

void vt100_get_stats(const vt100_t *vt, vt100_stats_t *out)
{
    if (out != NULL) {
        *out = vt->stats;
    }
}