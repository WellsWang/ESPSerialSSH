#include "term_input.h"

#include <string.h>

#include "term_profile.h"

/* The Freedom 100 sends F1..F10 as SOH + an uppercase marker: 0x40 + n is
 * F(n+1). F1 = ^A @, F2 = ^A A ... F10 = ^A I. */
int term_input_fkey_from_bytes(uint8_t b1, uint8_t b2)
{
    if (b1 == 0x01 && b2 >= 0x40 && b2 <= 0x49) {
        return (int)(b2 - 0x3F); /* 1..10 */
    }
    return 0;
}

/* xterm-style function keys:
 *   F1..F4  = ESC O P/Q/R/S (application pad)
 *   F5      = ESC [ 1 5 ~
 *   F6..F10 = ESC [ 1 7 ~ .. ESC [ 2 1 ~
 * F11/F12 are provided for completeness. */
static const char *const s_fkey_seq[12] = {
    "\x1bOP", "\x1bOQ", "\x1bOR", "\x1bOS",
    "\x1b[15~", "\x1b[17~", "\x1b[18~", "\x1b[19~", "\x1b[20~", "\x1b[21~",
    "\x1b[23~", "\x1b[24~",
};
static const uint8_t s_fkey_len[12] = {3, 3, 3, 3, 5, 5, 5, 5, 5, 5, 5, 5};

size_t term_input_fkey_seq(int fkey, char *out, size_t cap)
{
    if (fkey < 1 || fkey > 12) {
        return 0;
    }
    size_t len = s_fkey_len[fkey - 1];
    if (out == NULL || cap < len) {
        return 0;
    }
    memcpy(out, s_fkey_seq[fkey - 1], len);
    return len;
}

void term_input_init(term_input_t *in, const struct term_profile *profile)
{
    if (in == NULL) {
        return;
    }
    in->profile = profile;
    in->state = 0;
    in->hold = 0;
}

/* Stream-convert one chunk of terminal input into host input. In native
 * TeleVideo 910 mode the Freedom 100 sends its arrows as ^K/^V/^H/^L and its
 * F-keys as ^A @..I; those are rewritten to the standard sequences a 104-key
 * keyboard uses (arrows = ESC [ A-D, F1-F10 = ESC O P../ESC [ 15~..21~, RUB
 * OUT = DEL becomes the backspace byte). All other bytes pass through
 * unchanged. Writing past cap stops conversion and returns what fit. */
size_t term_input_feed(term_input_t *in, const uint8_t *data, size_t len,
                       char *out, size_t cap)
{
    if (in == NULL || data == NULL) {
        return 0;
    }
    if (out == NULL || cap == 0) {
        return 0;
    }

    bool native = in->profile != NULL && in->profile->native;
    size_t o = 0;

    for (size_t i = 0; i < len; i++) {
        uint8_t b = data[i];

        /* State 2: the byte right after a converted F-key macro. A CR that
         * completes the macro is dropped; anything else is real input. */
        if (in->state == 2) {
            in->state = 0;
            if (b == 0x0D) {
                continue;
            }
        }

        if (in->state == 0) {
            if (native) {
                switch (b) {
                case 0x0B: /* ^K: up arrow */
                    if (o + 3 <= cap) {
                        out[o++] = 0x1B; out[o++] = '['; out[o++] = 'A';
                    }
                    continue;
                case 0x16: /* ^V: down arrow */
                    if (o + 3 <= cap) {
                        out[o++] = 0x1B; out[o++] = '['; out[o++] = 'B';
                    }
                    continue;
                case 0x0C: /* ^L: right arrow */
                    if (o + 3 <= cap) {
                        out[o++] = 0x1B; out[o++] = '['; out[o++] = 'C';
                    }
                    continue;
                case 0x08: /* ^H: left arrow (same byte as the BS key) */
                    if (o + 3 <= cap) {
                        out[o++] = 0x1B; out[o++] = '['; out[o++] = 'D';
                    }
                    continue;
                case 0x7F: /* RUB OUT becomes the standard backspace byte */
                    if (o < cap) {
                        out[o++] = 0x08;
                    }
                    continue;
                case 0x01: /* possible F-key macro prefix */
                    in->state = 1;
                    in->hold = b;
                    continue;
                default:
                    break;
                }
            }
            if (o < cap) {
                out[o++] = (char)b;
            }
            continue;
        }

        /* State 1: decide whether the held SOH starts an F-key macro. */
        int fkey = native ? term_input_fkey_from_bytes(in->hold, b) : 0;
        if (fkey > 0) {
            size_t n = term_input_fkey_seq(fkey, out + o, cap - o);
            if (n > 0) {
                o += n;
                in->state = 2; /* wait for the macro's trailing CR */
                continue;
            }
            /* No room for the sequence: fall back to the raw bytes. */
            if (o + 2 <= cap) {
                out[o++] = (char)in->hold;
                out[o++] = (char)b;
            }
            in->state = 0;
            continue;
        }

        /* Not an F-key: emit the held SOH first, then this byte. */
        if (o < cap) {
            out[o++] = (char)in->hold;
        }
        in->state = 0;
        if (native && b == 0x01) {
            in->state = 1; /* start a new macro candidate */
            in->hold = b;
            continue;
        }
        if (o < cap) {
            out[o++] = (char)b;
        }
    }

    return o;
}