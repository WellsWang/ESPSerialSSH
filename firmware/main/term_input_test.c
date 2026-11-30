/*
 * Unit tests for the terminal input translator.
 *
 * Pure C, runs on the device (menu self-test) and on a PC.
 */

#include "term_input.h"

#include <stdio.h>
#include <string.h>

#include "term_profile.h"

static int s_checks;
static int s_failures;

static void check(bool condition, const char *name)
{
    s_checks++;
    if (!condition) {
        s_failures++;
        printf("  FAIL %s\n", name);
    }
}

static bool feed_is(term_input_t *in, const uint8_t *inp, size_t in_len,
                    const char *expected, size_t expected_len)
{
    char out[48];
    size_t n = term_input_feed(in, inp, in_len, out, sizeof(out));
    if (n != expected_len) {
        printf("    feed: got %u bytes, wanted %u\n", (unsigned)n,
               (unsigned)expected_len);
        return false;
    }
    return memcmp(out, expected, expected_len) == 0;
}

int term_input_test_run(void)
{
    s_checks = 0;
    s_failures = 0;

    printf("[term-input] starting\n");

    const term_profile_t *tv = term_profile_get(TERM_PROFILE_TV910);
    const term_profile_t *vt = term_profile_get(TERM_PROFILE_VT100);

    printf("[term-input] fkey decode\n");
    check(term_input_fkey_from_bytes(0x01, 0x40) == 1, "F1 is ^A @");
    check(term_input_fkey_from_bytes(0x01, 0x41) == 2, "F2 is ^A A");
    check(term_input_fkey_from_bytes(0x01, 0x44) == 5, "F5 is ^A D");
    check(term_input_fkey_from_bytes(0x01, 0x49) == 10, "F10 is ^A I");
    check(term_input_fkey_from_bytes(0x01, 0x4A) == 0, "^A J is not an F-key");
    check(term_input_fkey_from_bytes(0x01, 0x20) == 0, "^A space is not an F-key");
    check(term_input_fkey_from_bytes(0x41, 0x40) == 0, "plain letters are not F-keys");

    printf("[term-input] standard sequences\n");
    check(feed_is(NULL, NULL, 0, "", 0), "idle no-op");
    char seq[8];
    check(term_input_fkey_seq(1, seq, sizeof(seq)) == 3 &&
              memcmp(seq, "\x1bOP", 3) == 0,
          "F1 = ESC O P");
    check(term_input_fkey_seq(4, seq, sizeof(seq)) == 3 &&
              memcmp(seq, "\x1bOS", 3) == 0,
          "F4 = ESC O S");
    check(term_input_fkey_seq(5, seq, sizeof(seq)) == 5 &&
              memcmp(seq, "\x1b[15~", 5) == 0,
          "F5 = ESC [ 15 ~");
    check(term_input_fkey_seq(10, seq, sizeof(seq)) == 5 &&
              memcmp(seq, "\x1b[21~", 5) == 0,
          "F10 = ESC [ 21 ~");
    check(term_input_fkey_seq(0, seq, sizeof(seq)) == 0, "F0 rejected");
    check(term_input_fkey_seq(13, seq, sizeof(seq)) == 0, "F13 rejected");
    check(term_input_fkey_seq(1, seq, 2) == 0, "short buffer rejected");

    printf("[term-input] TVI910 stream\n");
    term_input_t in;
    term_input_init(&in, tv);
    check(feed_is(&in, (const uint8_t *)"ab", 2, "ab", 2),
          "plain text passes through");
    check(feed_is(&in, (const uint8_t *)"\x01@\x0d", 3, "\x1bOP", 3),
          "F1 macro becomes ESC O P, CR dropped");
    check(feed_is(&in, (const uint8_t *)"\x01I\x0d", 3, "\x1b[21~", 5),
          "F10 macro becomes ESC [ 21 ~");

    printf("[term-input] arrows and RUB OUT\n");
    term_input_init(&in, tv);
    check(feed_is(&in, (const uint8_t *)"\x0b", 1, "\x1b[A", 3), "^K = up");
    check(feed_is(&in, (const uint8_t *)"\x16", 1, "\x1b[B", 3), "^V = down");
    check(feed_is(&in, (const uint8_t *)"\x0c", 1, "\x1b[C", 3), "^L = right");
    check(feed_is(&in, (const uint8_t *)"\x08", 1, "\x1b[D", 3), "^H = left");
    check(feed_is(&in, (const uint8_t *)"\x7f", 1, "\x08", 1),
          "RUB OUT becomes backspace");

    term_input_init(&in, tv);
    check(feed_is(&in, (const uint8_t *)"a\x0b", 2, "a\x1b[A", 4),
          "text and an arrow mix");
    check(feed_is(&in, (const uint8_t *)"\x0b\x16\x0c\x08", 4,
                  "\x1b[A\x1b[B\x1b[C\x1b[D", 12),
          "four arrows in one burst");

    term_input_init(&in, tv);
    check(feed_is(&in, (const uint8_t *)"\x01", 1, "", 0),
          "macro split: SOH held");
    check(feed_is(&in, (const uint8_t *)"@\x0d", 2, "\x1bOP", 3),
          "macro split: rest arrives later");
    check(feed_is(&in, (const uint8_t *)"x", 1, "x", 1),
          "stream continues after macro");

    term_input_init(&in, tv);
    check(feed_is(&in, (const uint8_t *)"\x01@", 2, "\x1bOP", 3),
          "macro without CR still converts");
    check(feed_is(&in, (const uint8_t *)"\x01Z\x0d", 3, "\x01Z\x0d", 3),
          "non-F SOH passes through with its CR");

    term_input_init(&in, tv);
    check(feed_is(&in, (const uint8_t *)"\x01Z", 2, "\x01Z", 2),
          "^A + letter is not an F-key");
    check(feed_is(&in, (const uint8_t *)"\x01\x01@", 3, "\x01\x1bOP", 4),
          "double SOH: first is text, second starts a macro");

    printf("[term-input] VT100 stream untouched\n");
    term_input_init(&in, vt);
    check(feed_is(&in, (const uint8_t *)"\x01@\x0d", 3, "\x01@\x0d", 3),
          "VT100 profile never translates ^A @");
    check(feed_is(&in, (const uint8_t *)"\x0b\x16\x0c\x08\x7f", 5,
                  "\x0b\x16\x0c\x08\x7f", 5),
          "VT100 profile passes arrows and DEL through");

    printf("[term-input] %d check(s), %d failure(s)\n", s_checks, s_failures);
    return s_failures;
}