/*
 * Unit tests for the terminal profile table and sequence emitters.
 *
 * Pure C, runs on the device (menu self-test) and on a PC.
 */

#include "term_profile.h"

#include <stdio.h>
#include <string.h>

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

static bool bytes_are(const char *buf, size_t len, const char *expected,
                      size_t expected_len)
{
    return len == expected_len && memcmp(buf, expected, expected_len) == 0;
}

int term_profile_test_run(void)
{
    s_checks = 0;
    s_failures = 0;

    const term_profile_t *vt = term_profile_get(TERM_PROFILE_VT100);
    const term_profile_t *tv = term_profile_get(TERM_PROFILE_TV910);

    printf("[term-test] table\n");
    check(vt != NULL && strcmp(vt->term, "vt100") == 0, "VT100 TERM string");
    check(tv != NULL && strcmp(tv->term, "tvi910") == 0, "TVI910 TERM string");
    check(vt != NULL && !vt->native, "VT100 is not native");
    check(tv != NULL && tv->native, "TVI910 is native");
    check(tv != NULL && tv->cols == 80 && tv->rows == 24, "TVI910 is 80x24");
    check(term_profile_from_level(false) == TERM_PROFILE_VT100, "strap low");
    check(term_profile_from_level(true) == TERM_PROFILE_TV910, "strap high");
    check(term_profile_get((term_profile_id_t)99) == vt, "invalid id falls back");

    printf("[term-test] cursor addressing\n");
    char buf[32];
    size_t n = term_profile_cup(tv, buf, sizeof(buf), 0, 0);
    check(bytes_are(buf, n, "\x1b=  ", 4), "TVI910 CUP 1,1");
    n = term_profile_cup(tv, buf, sizeof(buf), 23, 79);
    check(bytes_are(buf, n, "\x1b=7o", 4), "TVI910 CUP 24,80");
    n = term_profile_cup(vt, buf, sizeof(buf), 0, 0);
    check(bytes_are(buf, n, "\x1b[1;1H", 6), "VT100 CUP 1,1");
    n = term_profile_cup(vt, buf, sizeof(buf), 23, 79);
    check(bytes_are(buf, n, "\x1b[24;80H", 8), "VT100 CUP 24,80");

    printf("[term-test] attributes and erase\n");
    n = term_profile_clear(tv, buf, sizeof(buf));
    check(n == 8 && buf[0] == 0x1A && memcmp(buf + 1, "\x1b=  ", 4) == 0 &&
              memcmp(buf + 5, "\x1bG0", 3) == 0,
          "TVI910 clear");
    n = term_profile_clear(vt, buf, sizeof(buf));
    check(bytes_are(buf, n, "\x1b[2J\x1b[H", 7), "VT100 clear");
    n = term_profile_el(tv, buf, sizeof(buf));
    check(bytes_are(buf, n, "\x1bT", 2), "TVI910 EL");
    n = term_profile_el(vt, buf, sizeof(buf));
    check(bytes_are(buf, n, "\x1b[K", 3), "VT100 EL");
    n = term_profile_ed(tv, buf, sizeof(buf));
    check(bytes_are(buf, n, "\x1bY", 2), "TVI910 ED");
    n = term_profile_reverse(tv, buf, sizeof(buf), true);
    check(bytes_are(buf, n, "\x1bG4", 3), "TVI910 reverse on");
    n = term_profile_reverse(tv, buf, sizeof(buf), false);
    check(bytes_are(buf, n, "\x1bG0", 3), "TVI910 reverse off");
    n = term_profile_reverse(vt, buf, sizeof(buf), true);
    check(bytes_are(buf, n, "\x1b[7m", 4), "VT100 reverse on");
    n = term_profile_reverse(vt, buf, sizeof(buf), false);
    check(bytes_are(buf, n, "\x1b[27m", 5), "VT100 reverse off");

    printf("[term-test] key map\n");
    check(term_profile_key_special(tv, 0x0B) == TERM_KEY_UP, "TVI910 up");
    check(term_profile_key_special(tv, 0x0A) == TERM_KEY_DOWN, "TVI910 down");
    check(term_profile_key_special(tv, 0x16) == TERM_KEY_DOWN,
          "TVI910 ^V down");
    check(term_profile_key_special(tv, 0x0C) == TERM_KEY_RIGHT, "TVI910 right");
    check(term_profile_key_special(tv, 0x08) == TERM_KEY_LEFT, "TVI910 left");
    check(term_profile_key_special(tv, 0x7F) == TERM_KEY_BACKSPACE,
          "TVI910 RUB OUT = backspace");
    check(term_profile_key_special(tv, 0x0D) == TERM_KEY_ENTER, "TVI910 enter");
    check(term_profile_key_special(tv, 0x12) == TERM_KEY_REDRAW, "TVI910 redraw");
    check(term_profile_key_special(vt, 0x0C) == TERM_KEY_REDRAW, "VT100 redraw");
    check(term_profile_key_special(vt, 0x0A) == TERM_KEY_ENTER, "VT100 LF enter");

    printf("[term-test] %d check(s), %d failure(s)\n", s_checks, s_failures);
    return s_failures;
}
