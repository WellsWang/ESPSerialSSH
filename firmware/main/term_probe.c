/*
 * Terminal sequence probe.
 *
 * Paints labelled patterns on the attached terminal using the active profile:
 *
 *   PASS A - layout grid: a digit ruler, a +/- column ruler, and R03..R24 row
 *            markers with an X column marker. Reveals any cursor addressing
 *            offset (row or column) and the auto-wrap point.
 *   PASS B - sequences: erase-to-end-of-line, reverse video, and 79/80
 *            character full width rows. Reveals EL and reverse support and
 *            early-wrap behaviour.
 *
 * Repeats every few seconds until power is cycled. Enabled by
 * CONFIG_ESPSERIALSSH_TERM_PROBE (default off).
 */

#include "term_probe.h"

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "terminal_uart.h"

#define TX_CHUNK 32
#define TX_GAP_MS 5

static void tx(const char *data, size_t len)
{
    size_t off = 0;
    while (off < len) {
        size_t n = len - off;
        if (n > TX_CHUNK) {
            n = TX_CHUNK;
        }
        size_t sent = terminal_uart_write((const uint8_t *)data + off, n,
                                          pdMS_TO_TICKS(500));
        off += sent;
        if (sent == 0 || off >= len) {
            break;
        }
        terminal_uart_wait_tx_idle(pdMS_TO_TICKS(500));
        vTaskDelay(pdMS_TO_TICKS(TX_GAP_MS));
    }
}

static void print(const char *text)
{
    tx(text, strlen(text));
}

static void clear(const term_profile_t *p)
{
    char buf[16];
    size_t n = term_profile_clear(p, buf, sizeof(buf));
    if (n > 0) {
        tx(buf, n);
    }
}

static void cup(const term_profile_t *p, int row, int col)
{
    char buf[8];
    size_t n = term_profile_cup(p, buf, sizeof(buf), row, col);
    if (n > 0) {
        tx(buf, n);
    }
}

static void reverse(const term_profile_t *p, bool on)
{
    char buf[8];
    size_t n = term_profile_reverse(p, buf, sizeof(buf), on);
    if (n > 0) {
        tx(buf, n);
    }
}

static void probe_layout(const term_profile_t *p)
{
    clear(p);

    cup(p, 0, 0);
    print("PASS A: cursor addressing / layout grid");

    const char *digits =
        "01234567890123456789012345678901234567890123456789012345678901234567890123456789";
    cup(p, 1, 0);
    print(digits); /* exactly 80 characters, no prefix */

    char ruler[81];
    for (int i = 0; i < 80; i++) {
        ruler[i] = (i % 10 == 0) ? '+' : '-';
    }
    ruler[80] = '\0';
    cup(p, 2, 0);
    print(ruler); /* '+' on every column that is a multiple of ten */

    for (int r = 3; r <= 23; r++) {
        cup(p, r, 2);
        char marker[16];
        snprintf(marker, sizeof(marker), "R%02d", r + 1);
        print(marker);
        cup(p, r, 61);
        print("X");
    }
}

static void probe_sequences(const term_profile_t *p)
{
    clear(p);

    cup(p, 0, 0);
    print("PASS B: erase / reverse / wrap");

    /* Erase-to-end-of-line: every row shows "EL:SHORT" when EL works. */
    for (int i = 1; i <= 3; i++) {
        cup(p, i, 0);
        print("EL:");
        print("AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA");
        cup(p, i, 0);
        print("SHORT");
        char buf[8];
        size_t n = term_profile_el(p, buf, sizeof(buf));
        if (n > 0) {
            tx(buf, n);
        }
    }

    /* Reverse video: "REVERSE-ON" must be highlighted, the rest plain. */
    cup(p, 4, 0);
    reverse(p, true);
    print("REVERSE-ON");
    reverse(p, false);
    print(" PLAIN");

    /* 79 characters across (columns 1..79): must stay on one line. */
    cup(p, 6, 0);
    print("<79:");
    char row79[80];
    memset(row79, '#', 79);
    row79[79] = '\0';
    print(row79);
    print(";");

    /* 80 characters: may wrap; if the whole screen scrolls, tell me. */
    cup(p, 7, 0);
    print("<80:");
    char row80[81];
    memset(row80, '#', 80);
    row80[80] = '\0';
    print(row80);
    print(";");
}

void term_probe_run(const term_profile_t *profile)
{
    const term_profile_t *p = profile != NULL ? profile
                                              : term_profile_get(TERM_PROFILE_VT100);

    int pass = 0;
    while (true) {
        if (pass++ % 2 == 0) {
            probe_layout(p);
        } else {
            probe_sequences(p);
        }
        vTaskDelay(pdMS_TO_TICKS(6000));
    }
}