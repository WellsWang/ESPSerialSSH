/*
 * Terminal input translation.
 *
 * The Freedom 100 in TeleVideo 910 mode does not send real function keys.
 * Its F1..F10 keys transmit a two-byte macro - SOH followed by an uppercase
 * marker (@ .. I for F1 .. F10) - and the macro is closed by a carriage
 * return. In a plain shell that comes out as "^A@" plus Enter, which htop
 * and friends cannot use.
 *
 * This module rewrites those macros into standard ECMA-48 / xterm function
 * keys (F1-F4 = ESC O P..S, F5-F10 = ESC [ 15~..21~) before they reach the
 * SSH channel. The matching kf1..kf10 capabilities live in the tvi910
 * terminfo, so ncurses/readline/htop see the real F-keys. Everything else
 * passes through byte for byte. The module is pure C and unit-tested on a PC.
 */

#ifndef TERM_INPUT_H
#define TERM_INPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct term_profile; /* opaque; see term_profile.h */

typedef struct {
    const struct term_profile *profile; /* NULL or VT100 profile: no translation */
    int state;                          /* 0 idle, 1 holding SOH, 2 drop one CR */
    uint8_t hold;                       /* the SOH byte held while deciding */
} term_input_t;

void term_input_init(term_input_t *in, const struct term_profile *profile);

/* Decode the two bytes of the Freedom 100 F-key macro. Returns 1..10, or 0
 * when the pair is not an F-key. */
int term_input_fkey_from_bytes(uint8_t b1, uint8_t b2);

/* Standard xterm function-key sequence for fkey 1..10 (12 also accepted).
 * Returns the number of bytes written, or 0 if the buffer is too small. */
size_t term_input_fkey_seq(int fkey, char *out, size_t cap);

/* Stream-convert one chunk of terminal input into host input. Macros are
 * replaced by their standard F-key sequences (and the macro's trailing CR is
 * dropped); all other bytes pass through unchanged. Writing past cap stops
 * conversion and returns what fit. */
size_t term_input_feed(term_input_t *in, const uint8_t *data, size_t len,
                       char *out, size_t cap);

/* Unit tests: number of failed checks (0 = all passed). */
int term_input_test_run(void);

#endif