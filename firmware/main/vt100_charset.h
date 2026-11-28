/*
 * Character set helpers for the VT100 adapter: a strict streaming UTF-8 decoder,
 * Latin-1 accent stripping and Unicode box drawing to DEC Special Graphics.
 *
 * Pure C, no dependencies beyond the standard library.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t buf[4];
    uint8_t len;
    uint8_t need;
    uint8_t replay;
    bool has_replay;
} utf8_decoder_t;

void utf8_decoder_reset(utf8_decoder_t *dec);

/*
 * Push one byte.
 * Returns 1 when a code point is complete (*cp is set), 0 when more bytes are
 * needed, -1 when the sequence is invalid. On -1 with `has_replay` set, the
 * caller should process `replay` again as a fresh byte.
 */
int utf8_decode_push(utf8_decoder_t *dec, uint8_t byte, uint32_t *cp);

/* True when the decoder is holding a partial sequence. */
bool utf8_decoder_pending(const utf8_decoder_t *dec);

/* Latin-1 letters to ASCII, e.g. U+00E9 -> "e". NULL when not a letter. */
const char *charset_strip_accent(uint32_t cp);

/* Unicode box drawing (U+2500..U+257F) to a DEC Special Graphics character.
 * Returns 0 when there is no mapping. */
char charset_dec_graphic(uint32_t cp);

/* Unicode box drawing / blocks to a plain ASCII approximation for terminals
 * without DEC Special Graphics (the native TeleVideo 910 profile).
 * Returns 0 when there is no mapping. */
char charset_ascii_graphic(uint32_t cp);