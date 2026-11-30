#include "vt100_charset.h"

#include <stddef.h>

void utf8_decoder_reset(utf8_decoder_t *dec)
{
    dec->buf[0] = 0;
    dec->buf[1] = 0;
    dec->buf[2] = 0;
    dec->buf[3] = 0;
    dec->len = 0;
    dec->need = 0;
    dec->replay = 0;
    dec->has_replay = false;
}

bool utf8_decoder_pending(const utf8_decoder_t *dec)
{
    return dec->len > 0;
}

static uint32_t continuation_mask(uint8_t need)
{
    switch (need) {
    case 1:
        return 0x80;
    case 2:
        return 0x800;
    default:
        return 0x10000;
    }
}

int utf8_decode_push(utf8_decoder_t *dec, uint8_t byte, uint32_t *cp)
{
    dec->has_replay = false;

    if (dec->len == 0) {
        if (byte < 0x80) {
            *cp = byte;
            return 1;
        }
        if (byte >= 0xC2 && byte <= 0xDF) {
            dec->need = 1;
        } else if (byte >= 0xE0 && byte <= 0xEF) {
            dec->need = 2;
        } else if (byte >= 0xF0 && byte <= 0xF4) {
            dec->need = 3;
        } else {
            return -1; /* stray continuation byte or invalid lead */
        }
        dec->buf[0] = byte;
        dec->len = 1;
        return 0;
    }

    if ((byte & 0xC0) != 0x80) {
        dec->len = 0;
        dec->need = 0;
        dec->replay = byte;
        dec->has_replay = true;
        return -1;
    }

    dec->buf[dec->len++] = byte;
    if (dec->len <= dec->need) {
        return 0;
    }

    uint32_t value = dec->buf[0] & (0x1Fu >> (dec->need - 1));
    for (uint8_t i = 1; i <= dec->need; i++) {
        value = (value << 6) | (dec->buf[i] & 0x3F);
    }

    uint8_t need = dec->need;
    dec->len = 0;
    dec->need = 0;

    if (value < continuation_mask(need) || value > 0x10FFFF ||
        (value >= 0xD800 && value <= 0xDFFF)) {
        return -1;
    }

    *cp = value;
    return 1;
}

const char *charset_strip_accent(uint32_t cp)
{
    switch (cp) {
    /* Common Unicode punctuation from C.UTF-8 boxes (apt, dpkg, editors):
     * smart quotes, dashes, the ellipsis and the middle dot map to their
     * ASCII form instead of the generic replacement character. */
    case 0x2018: case 0x2019: case 0x201A: case 0x201B: return "'";
    case 0x201C: case 0x201D: case 0x201E: case 0x201F: return "\"";
    case 0x2013: case 0x2014: case 0x2015: return "-";
    case 0x2026: return "...";
    case 0x00B7: return ".";

    case 0x00A0: return " "; /* no-break space */
    case 0x00C0: case 0x00C1: case 0x00C2: case 0x00C3: case 0x00C4:
    case 0x00C5: return "A";
    case 0x00C6: return "AE";
    case 0x00C7: return "C";
    case 0x00C8: case 0x00C9: case 0x00CA: case 0x00CB: return "E";
    case 0x00CC: case 0x00CD: case 0x00CE: case 0x00CF: return "I";
    case 0x00D0: return "D";
    case 0x00D1: return "N";
    case 0x00D2: case 0x00D3: case 0x00D4: case 0x00D5: case 0x00D6:
    case 0x00D8: return "O";
    case 0x00D7: return "x";
    case 0x00D9: case 0x00DA: case 0x00DB: case 0x00DC: return "U";
    case 0x00DD: return "Y";
    case 0x00DE: return "TH";
    case 0x00DF: return "ss";

    case 0x00E0: case 0x00E1: case 0x00E2: case 0x00E3: case 0x00E4:
    case 0x00E5: return "a";
    case 0x00E6: return "ae";
    case 0x00E7: return "c";
    case 0x00E8: case 0x00E9: case 0x00EA: case 0x00EB: return "e";
    case 0x00EC: case 0x00ED: case 0x00EE: case 0x00EF: return "i";
    case 0x00F0: return "d";
    case 0x00F1: return "n";
    case 0x00F2: case 0x00F3: case 0x00F4: case 0x00F5: case 0x00F6:
    case 0x00F8: return "o";
    case 0x00F7: return "/";
    case 0x00F9: case 0x00FA: case 0x00FB: case 0x00FC: return "u";
    case 0x00FD: return "y";
    case 0x00FE: return "th";
    case 0x00FF: return "y";
    default:
        return NULL;
    }
}

char charset_dec_graphic(uint32_t cp)
{
    switch (cp) {
    case 0x2500: case 0x2501: case 0x2550: return 'q'; /* horizontal */
    case 0x2502: case 0x2503: case 0x2551: return 'x'; /* vertical */

    case 0x250C: case 0x250F: case 0x2554: case 0x2552: return 'l';
    case 0x2510: case 0x2513: case 0x2557: case 0x2555: return 'k';
    case 0x2514: case 0x2517: case 0x255A: case 0x2558: return 'm';
    case 0x2518: case 0x251B: case 0x255D: case 0x255B: return 'j';

    case 0x251C: case 0x2523: case 0x2560: case 0x255E: return 't';
    case 0x2524: case 0x252B: case 0x2563: case 0x2561: return 'u';
    case 0x252C: case 0x2533: case 0x2566: case 0x2564: return 'w';
    case 0x2534: case 0x253B: case 0x2569: case 0x2567: return 'v';
    case 0x253C: case 0x254B: case 0x256C: case 0x256B: return 'n';

    default:
        return 0;
    }
}

char charset_ascii_graphic(uint32_t cp)
{
    switch (cp) {
    case 0x2500: case 0x2501: case 0x2550: return '-'; /* horizontal */
    case 0x2502: case 0x2503: case 0x2551: return '|'; /* vertical */
    default:
        break;
    }

    if (cp >= 0x250C && cp <= 0x257F) {
        return '+'; /* corners, tees, crosses */
    }
    if (cp >= 0x2580 && cp <= 0x259F) {
        return '#'; /* block elements */
    }
    return 0;
}