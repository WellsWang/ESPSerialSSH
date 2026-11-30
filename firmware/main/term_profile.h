/*
 * Terminal profiles.
 *
 * The device can drive two kinds of serial terminal:
 *
 *   VT100        - ANSI/DEC sequences, TERM=vt100, stream adapted by vt100.c
 *   TeleVideo 910 - native TVI910 sequences, TERM=tvi910, stream passed through
 *
 * The profile is selected with a GPIO strap at boot (low = VT100, high =
 * TeleVideo 910). This module is pure C so the emitters and the key map can be
 * unit-tested on a PC.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    TERM_PROFILE_VT100 = 0,
    TERM_PROFILE_TV910,
} term_profile_id_t;

typedef enum {
    TERM_KEY_NONE = 0,
    TERM_KEY_UP,
    TERM_KEY_DOWN,
    TERM_KEY_LEFT,
    TERM_KEY_RIGHT,
    TERM_KEY_ENTER,
    TERM_KEY_BACKSPACE,
    TERM_KEY_REDRAW,
} term_key_t;

typedef struct term_profile {
    term_profile_id_t id;
    const char *name;       /* long name for logs and the menu */
    const char *short_name; /* fits in a menu banner */
    const char *term;       /* SSH TERM string */
    uint16_t cols;
    uint16_t rows;
    bool native;            /* true: no ANSI filtering, pass sequences through */
    bool has_reverse;       /* supports an inverse-video attribute */
    bool has_el;            /* supports erase-to-end-of-line */
    bool has_ed;            /* supports erase-to-end-of-screen */
    bool avoid_last_col;    /* never write the last column (auto-wrap safety) */
} term_profile_t;

const term_profile_t *term_profile_get(term_profile_id_t id);
const term_profile_t *term_profile_active(void);
void term_profile_set_active(const term_profile_t *profile);

/* Strap semantics: low = VT100, high = TeleVideo 910. */
term_profile_id_t term_profile_from_level(bool high);

/* Key map for single-byte keys. ESC sequences are decoded by the caller. */
term_key_t term_profile_key_special(const term_profile_t *profile, uint8_t ch);

/* Sequence emitters. All coordinates are 0-based. Each returns the number of
 * bytes written, or 0 when the output buffer is too small. */
size_t term_profile_clear(const term_profile_t *profile, char *out, size_t cap);
size_t term_profile_home(const term_profile_t *profile, char *out, size_t cap);
size_t term_profile_cup(const term_profile_t *profile, char *out, size_t cap,
                        int row, int col);
size_t term_profile_el(const term_profile_t *profile, char *out, size_t cap);
size_t term_profile_ed(const term_profile_t *profile, char *out, size_t cap);
size_t term_profile_reverse(const term_profile_t *profile, char *out, size_t cap,
                            bool on);

/* Unit tests: number of failed checks (0 = all passed). */
int term_profile_test_run(void);
