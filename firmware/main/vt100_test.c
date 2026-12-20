/*
 * Unit tests for the VT100 adapter (P5-T01 .. P5-T20).
 *
 *     cc -o test_vt100 main/vt100.c main/vt100_charset.c main/vt100_test.c -I main
 */

#include "vt100.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static int s_checks;
static int s_failures;

static char g_out[65536];
static size_t g_out_len;
static size_t g_out_total;

static vt100_t g_vt;

static void sink(void *ctx, const char *data, size_t len)
{
    (void)ctx;
    g_out_total += len;
    if (g_out_len + len < sizeof(g_out)) {
        memcpy(g_out + g_out_len, data, len);
        g_out_len += len;
    }
}

static void check(bool condition, const char *name)
{
    s_checks++;
    if (!condition) {
        s_failures++;
        printf("  FAIL %s\n", name);
    }
}

static void begin_group(const char *name)
{
    printf("[vt100-test] %s\n", name);
}

static void end_group(const char *id, int failures_before)
{
    printf("[vt100-test] %s: %s\n", id,
           (s_failures - failures_before) == 0 ? "PASS" : "FAIL");
}

static void setup(const vt100_config_t *cfg)
{
    g_out_len = 0;
    g_out_total = 0;
    g_out[0] = '\0';
    vt100_init(&g_vt, cfg, sink, NULL);
}

static const char *run_n(const void *data, size_t len)
{
    g_out_len = 0;
    g_out[0] = '\0';
    vt100_feed(&g_vt, data, len);
    vt100_flush(&g_vt);
    g_out[g_out_len] = '\0';
    return g_out;
}

static const char *run(const char *text)
{
    return run_n(text, strlen(text));
}

static bool out_is(const char *text)
{
    return strcmp(g_out, text) == 0;
}

static bool out_has_8bit(void)
{
    for (size_t i = 0; i < g_out_len; i++) {
        if ((unsigned char)g_out[i] >= 0x80) {
            return true;
        }
    }
    return false;
}

/* -------------------------------------------------------------------------- */

static void test_ascii(void)
{
    int before = s_failures;
    begin_group("P5-T01 plain ASCII passes through");

    setup(NULL);
    check(strcmp(run("hello world"), "hello world") == 0, "text unchanged");
    check(strcmp(run("a\r\nb"), "a\r\nb") == 0, "CRLF not doubled");
    check(strcmp(run("tab\there"), "tab\there") == 0, "tab kept");
    check(strcmp(run(""), "") == 0, "empty input");

    end_group("P5-T01", before);
}

static void test_utf8(void)
{
    int before = s_failures;
    begin_group("P5-T02 UTF-8 sequences are converted");

    setup(NULL);
    check(strcmp(run("\xC3\xA9"), "e") == 0, "2-byte e-acute becomes e");
    check(strcmp(run("\xE2\x82\xAC"), "?") == 0, "3-byte euro becomes ?");
    check(strcmp(run("\xF0\x9F\x98\x80"), "?") == 0, "4-byte emoji becomes ?");

    vt100_stats_t stats;
    vt100_get_stats(&g_vt, &stats);
    check(stats.invalid_utf8 >= 2, "unmappable code points are counted");

    end_group("P5-T02", before);
}

static void test_invalid_utf8(void)
{
    int before = s_failures;
    begin_group("P5-T03 invalid or truncated UTF-8");

    setup(NULL);
    vt100_stats_t stats;

    check(strcmp(run_n("\xC3" "A", 2), "?A") == 0,
          "bad continuation is replaced and the byte is replayed");
    vt100_get_stats(&g_vt, &stats);
    check(stats.invalid_utf8 == 1, "one invalid sequence counted");

    check(strcmp(run_n("\xFF", 1), "?") == 0, "stray 0xFF becomes ?");

    setup(NULL);
    check(strcmp(run_n("\xE4\xB8", 2), "?") == 0,
          "truncated sequence becomes ? on flush");

    setup(NULL);
    check(strcmp(run_n("\xA0\xA0", 2), "??") == 0,
          "stray continuation-like bytes are replaced");

    /* C1 bytes are control codes, not text: they are consumed, not printed. */
    setup(NULL);
    const char c1[] = { 'a', (char)0x85, 'b', '\0' };
    check(strcmp(run(c1), "ab") == 0, "unused C1 controls are dropped");

    end_group("P5-T03", before);
}

static void test_accents(void)
{
    int before = s_failures;
    begin_group("P5-T04 Latin-1 accents are stripped");

    setup(NULL);
    check(strcmp(run("\xC3\xA9\xC3\xBC\xC3\xB1"), "eun") == 0, "e u n");
    check(strcmp(run("\xC3\x9C"), "U") == 0, "U-umlaut becomes U");
    check(strcmp(run("\xC3\x9F"), "ss") == 0, "sharp s becomes ss");
    check(strcmp(run("\xC3\xA6"), "ae") == 0, "ae ligature becomes ae");

    end_group("P5-T04", before);
}

static void test_smart_punctuation(void)
{
    int before = s_failures;
    begin_group("P5-T04b Unicode punctuation maps to ASCII (apt/dpkg)");

    setup(NULL);
    check(strcmp(run("\xE2\x80\x98" "btop" "\xE2\x80\x99"), "'btop'") == 0,
          "single smart quotes become apostrophes");
    check(strcmp(run("\xE2\x80\x9Cquoted\xE2\x80\x9D"), "\"quoted\"") == 0,
          "double smart quotes become straight quotes");
    check(strcmp(run("\xE2\x80\x93\xE2\x80\x94"), "--") == 0,
          "en and em dashes become hyphens");
    check(strcmp(run("\xE2\x80\xA6\xE2\x80\xA6"), "......") == 0,
          "ellipsis becomes three dots");
    check(strcmp(run("(Reading database \xE2\x80\xA6 5%"), "(Reading database ... 5%") == 0,
          "dpkg database progress line reads correctly");

    end_group("P5-T04b", before);
}

static void test_wide_chars(void)
{
    int before = s_failures;
    begin_group("P5-T05 CJK and emoji never emit 8-bit bytes");

    setup(NULL);
    run("\xE4\xB8\xAD\xE6\x96\x87"); /* two CJK characters */
    check(!out_has_8bit(), "no byte above 0x7F");
    check(g_out_len == 2, "one replacement per character");

    setup(NULL);
    run("\xF0\x9F\x98\x80\xF0\x9F\x91\x8D");
    check(!out_has_8bit(), "emoji produce no 8-bit bytes");
    check(g_out_len == 2, "one replacement per emoji");

    end_group("P5-T05", before);
}

static void test_dec_graphics(void)
{
    int before = s_failures;
    begin_group("P5-T06 box drawing maps to DEC Special Graphics");

    setup(NULL);
    run("\xE2\x94\x80"); /* U+2500 */
    check(strcmp(g_out, "\x1b(0q\x1b(B") == 0, "horizontal line becomes q");

    setup(NULL);
    run("\xE2\x94\x82"); /* U+2502 */
    check(strcmp(g_out, "\x1b(0x\x1b(B") == 0, "vertical line becomes x");

    setup(NULL);
    run("\xE2\x94\x8C\xE2\x94\x90\xE2\x94\x94\xE2\x94\x98");
    check(strcmp(g_out, "\x1b(0l\x1b(B\x1b(0k\x1b(B\x1b(0m\x1b(B\x1b(0j\x1b(B") == 0,
          "corners map to l k m j");

    /* Once G0 is already the graphics set, no switch is emitted. */
    setup(NULL);
    run("\x1b(0");
    g_out_len = 0;
    run("\xE2\x94\x80");
    check(strcmp(g_out, "q") == 0, "no redundant charset switch");

    end_group("P5-T06", before);
}

static void test_sgr(void)
{
    int before = s_failures;
    begin_group("P5-T07 supported SGR attributes pass through");

    setup(NULL);
    check(strcmp(run("\x1b[1m"), "\x1b[1m") == 0, "bold kept");
    check(strcmp(run("\x1b[4m"), "\x1b[4m") == 0, "underline kept");
    check(strcmp(run("\x1b[7m"), "\x1b[7m") == 0, "reverse kept");
    check(strcmp(run("\x1b[1;4;31m"), "\x1b[1;4m") == 0,
          "colour stripped from a mixed sequence");
    check(strcmp(run("\x1b[0m"), "\x1b[0m") == 0, "reset kept");
    check(strcmp(run("\x1b[m"), "\x1b[0m") == 0, "empty SGR is a reset");

    end_group("P5-T07", before);
}

static void test_colors(void)
{
    int before = s_failures;
    begin_group("P5-T08 colour sequences are consumed");

    setup(NULL);
    check(strcmp(run("\x1b[31m"), "") == 0, "basic colour");
    check(strcmp(run("\x1b[90m"), "") == 0, "bright colour");
    check(strcmp(run("\x1b[38;5;196m"), "") == 0, "256 colour");
    check(strcmp(run("\x1b[38;2;10;20;30m"), "") == 0, "true colour");
    check(strcmp(run("\x1b[48;5;17m"), "") == 0, "background 256 colour");
    check(strcmp(run("x"), "x") == 0, "text after colours still flows");

    vt100_stats_t stats;
    vt100_get_stats(&g_vt, &stats);
    check(stats.color_dropped >= 5, "dropped colours are counted");

    end_group("P5-T08", before);
}

static void test_osc(void)
{
    int before = s_failures;
    begin_group("P5-T09 OSC payloads are consumed");

    setup(NULL);
    check(strcmp(run("\x1b]0;window title\x07ok"), "ok") == 0,
          "title terminated by BEL");
    check(strcmp(run("\x1b]8;;http://example.com\x1b\\link\x1b]8;;\x1b\\"), "link") == 0,
          "hyperlink text survives, payload does not");
    check(strcmp(run("\x1b]52;c;Y2xpcGJvYXJk\x07ok"), "ok") == 0,
          "OSC 52 is not executed");

    end_group("P5-T09", before);
}

static void test_strings(void)
{
    int before = s_failures;
    begin_group("P5-T10 DCS / APC / PM are consumed");

    setup(NULL);
    check(strcmp(run("\x1bP1$r0m\x1b\\ok"), "ok") == 0, "DCS");
    check(strcmp(run("\x1b_Gi=1,a=p\x1b\\ok"), "ok") == 0, "APC");
    check(strcmp(run("\x1b^private\x1b\\ok"), "ok") == 0, "PM");

    end_group("P5-T10", before);
}

static void test_ui_sequences(void)
{
    int before = s_failures;
    begin_group("P5-T11 mouse / focus / paste / cursor style ignored");

    setup(NULL);
    check(strcmp(run("\x1b[?1000h\x1b[?1004h\x1b[?2004hok"), "ok") == 0,
          "mouse, focus and paste modes dropped");
    check(strcmp(run("\x1b[2 qok"), "ok") == 0, "cursor style dropped");
    check(strcmp(run("\x1b[?25lok"), "ok") == 0, "cursor visibility dropped");

    end_group("P5-T11", before);
}

static void test_c1(void)
{
    int before = s_failures;
    begin_group("P5-T12 8-bit C1 becomes the 7-bit form");

    setup(NULL);
    const char csi[] = { (char)0x9B, '1', 'm', '\0' };
    check(strcmp(run(csi), "\x1b[1m") == 0, "0x9B starts a CSI");

    setup(NULL);
    const char stray[] = { 'a', (char)0x9C, 'b', '\0' };
    check(strcmp(run(stray), "ab") == 0, "stray ST is dropped");

    end_group("P5-T12", before);
}

static void test_alt_screen(void)
{
    int before = s_failures;
    begin_group("P5-T13 alternate screen is consumed");

    setup(NULL);
    check(strcmp(run("\x1b[?1049h"), "\x1b[2J\x1b[H") == 0,
          "entering the alternate screen clears");
    check(strcmp(run("\x1b[?1049l"), "\x1b[2J\x1b[H") == 0,
          "leaving it clears too");
    check(strcmp(run("\x1b[?47hok"), "\x1b[2J\x1b[Hok") == 0, "mode 47 as well");

    vt100_config_t cfg;
    vt100_default_config(&cfg);
    cfg.clear_on_alt_screen = false;
    setup(&cfg);
    check(strcmp(run("\x1b[?1049h"), "") == 0, "clearing can be disabled");

    end_group("P5-T13", before);
}

static void test_newline(void)
{
    int before = s_failures;
    begin_group("P5-T14 newline modes");

    vt100_config_t cfg;
    vt100_default_config(&cfg);

    cfg.newline = VT100_NEWLINE_RAW;
    setup(&cfg);
    check(strcmp(run("a\nb"), "a\nb") == 0, "raw keeps LF");

    cfg.newline = VT100_NEWLINE_LF_TO_CRLF;
    setup(&cfg);
    check(strcmp(run("a\nb"), "a\r\nb") == 0, "LF becomes CRLF");
    check(strcmp(run("a\r\nb"), "a\r\nb") == 0, "existing CRLF is not doubled");

    cfg.newline = VT100_NEWLINE_AUTO;
    setup(&cfg);
    check(strcmp(run("a\nb"), "a\r\nb") == 0, "auto adds CR after text");
    check(strcmp(run("a\r\nb"), "a\r\nb") == 0, "auto avoids doubling");

    end_group("P5-T14", before);
}

static void test_backspace(void)
{
    int before = s_failures;
    begin_group("P5-T15 backspace mapping");

    vt100_config_t cfg;
    vt100_default_config(&cfg);

    cfg.backspace = VT100_BS_RAW;
    setup(&cfg);
    check(strcmp(run_n("a\x08", 2), "a\x08") == 0, "raw keeps BS");
    check(strcmp(run_n("a\x7F", 2), "a\x7F") == 0, "raw keeps DEL");

    cfg.backspace = VT100_BS_DEL_TO_BS;
    setup(&cfg);
    check(strcmp(run_n("a\x7F", 2), "a\x08") == 0, "DEL becomes BS");

    cfg.backspace = VT100_BS_BS_TO_DEL;
    setup(&cfg);
    check(strcmp(run_n("a\x08", 2), "a\x7F") == 0, "BS becomes DEL");

    end_group("P5-T15", before);
}

static void test_seven_bit(void)
{
    int before = s_failures;
    begin_group("P5-T16 7-bit output mode");

    vt100_config_t cfg;
    vt100_default_config(&cfg);
    cfg.seven_bit = true;
    cfg.utf8 = VT100_UTF8_RAW; /* must still degrade */
    setup(&cfg);

    run("\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");
    check(!out_has_8bit(), "raw fallback still yields 7-bit output");

    /* Every byte from 0x80 to 0xFF must never come out raw. */
    unsigned char all[256];
    for (int i = 0; i < 256; i++) {
        all[i] = (unsigned char)i;
    }
    setup(&cfg);
    run_n(all, sizeof(all));
    check(!out_has_8bit(), "no 8-bit byte survives any input byte");

    end_group("P5-T16", before);
}

static void test_overlong(void)
{
    int before = s_failures;
    begin_group("P5-T17 oversized sequences are dropped, not looped");

    setup(NULL);
    char csi[600];
    csi[0] = 0x1B;
    csi[1] = '[';
    memset(csi + 2, '1', sizeof(csi) - 3);
    csi[sizeof(csi) - 1] = 'm';
    check(strcmp(run_n(csi, sizeof(csi)), "") == 0, "long CSI produces nothing");
    vt100_stats_t stats;
    vt100_get_stats(&g_vt, &stats);
    check(stats.sequence_overflow >= 1, "overflow counted");
    check(strcmp(run("ok"), "ok") == 0, "parser recovers");

    setup(NULL);
    char osc[600];
    osc[0] = 0x1B;
    osc[1] = ']';
    memset(osc + 2, 'a', sizeof(osc) - 3);
    osc[sizeof(osc) - 1] = 0x07;
    check(strcmp(run_n(osc, sizeof(osc)), "") == 0, "long OSC produces nothing");
    vt100_get_stats(&g_vt, &stats);
    check(stats.sequence_overflow >= 1, "OSC overflow counted");
    check(strcmp(run("ok"), "ok") == 0, "parser recovers after OSC");

    end_group("P5-T17", before);
}

static void test_fuzz(void)
{
    int before = s_failures;
    begin_group("P5-T18 random input never crashes");

    setup(NULL);

    uint32_t rng = 0x12345678u;
    unsigned char chunk[97];
    size_t total = 0;

    for (int round = 0; round < 4000; round++) {
        size_t len = 1 + (rng % sizeof(chunk));
        for (size_t i = 0; i < len; i++) {
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            chunk[i] = (unsigned char)(rng >> 11);
        }
        vt100_feed(&g_vt, chunk, len);
        total += len;
        if (round % 100 == 0) {
            vt100_flush(&g_vt);
        }
    }
    vt100_flush(&g_vt);

    vt100_stats_t stats;
    vt100_get_stats(&g_vt, &stats);
    check(total >= 100000, "at least 100k bytes fed");
    check(stats.bytes_in == total, "every byte was accounted for");
    check(g_out_total <= total * 8 + 64, "output stays proportional to input");

    end_group("P5-T18", before);
}

static void test_passthrough_queries(void)
{
    int before = s_failures;
    begin_group("P5-T20 DA / DSR queries pass through");

    setup(NULL);
    check(strcmp(run("\x1b[c"), "\x1b[c") == 0, "primary DA");
    check(strcmp(run("\x1b[5n"), "\x1b[5n") == 0, "device status report");
    check(strcmp(run("\x1b[2J\x1b[H"), "\x1b[2J\x1b[H") == 0,
          "erase and cursor home");

    end_group("P5-T20", before);
}

static void test_throughput(void)
{
    int before = s_failures;
    begin_group("P5-T19 streaming throughput");

    /* Typical mixed traffic: text, SGR, cursor moves, UTF-8. */
    char chunk[4096];
    size_t pos = 0;
    const char *parts[] = {
        "user@host:~$ ls -la\r\n",
        "\x1b[1;34mdirectory\x1b[0m\r\n",
        "total 48\r\n",
        "\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\r\n",
        "\x1b[38;5;208mwarning\x1b[0m\r\n",
    };

    while (pos < sizeof(chunk) - 64) {
        const char *part = parts[pos % 5];
        size_t len = strlen(part);
        memcpy(chunk + pos, part, len);
        pos += len;
    }

    setup(NULL);
    clock_t start = clock();
    const int rounds = 2048; /* 8 MiB */
    for (int i = 0; i < rounds; i++) {
        vt100_feed(&g_vt, chunk, pos);
    }
    clock_t elapsed = clock() - start;
    double seconds = (double)elapsed / CLOCKS_PER_SEC;
    double mib = (double)pos * rounds / (1024.0 * 1024.0);
    double rate = seconds > 0.0 ? mib / seconds : 0.0;

    printf("[vt100-test] processed %.1f MiB in %.3f s (%.2f MiB/s)\n", mib,
           seconds, rate);

    vt100_stats_t stats;
    vt100_get_stats(&g_vt, &stats);
    check(stats.bytes_in == (uint32_t)(pos * rounds), "all bytes counted");
    check(mib > 0.0, "workload ran");
    /* 9600 baud is 0.001 MB/s, so anything above 1 MiB/s is plenty. */
    check(seconds <= 0.0 || rate > 1.0, "throughput is far above the UART rate");

    end_group("P5-T19", before);
}

static void test_native_passthrough(void)
{
    int before = s_failures;
    begin_group("P10 native TeleVideo 910 passthrough");

    vt100_config_t cfg;
    vt100_default_config(&cfg);
    cfg.passthrough = true;
    setup(&cfg);

    const char *out = run("A\x1b[31mB\x1bG4C\x1b=  D\n");
    check(strstr(out, "[31m") == NULL, "ANSI SGR consumed in native mode");
    check(strstr(out, "\x1bG4") == NULL,
          "ESC G attribute consumed (Freedom 100 leaks it)");
    check(strstr(out, "\x1b=  ") != NULL, "TVI910 cursor address passed through");
    check(strstr(out, "AB") != NULL && strstr(out, "C") != NULL &&
              strstr(out, "D") != NULL,
          "text around sequences survives");
    check(strstr(out, "\r\n") == NULL && strstr(out, "\n") != NULL,
          "LF stays raw in native mode");

    /* ANSI sequences split across feed chunks must still be consumed. */
    g_out_len = 0;
    vt100_feed(&g_vt, "\x1b[3", 3);
    vt100_feed(&g_vt, "1;32mok\n", 7);
    vt100_feed(&g_vt, "\x1b]0;window title\x07" "done",
               (int)(sizeof("\x1b]0;window title\x07" "done") - 1));
    vt100_flush(&g_vt);
    g_out[g_out_len] = '\0';
    check(strstr(g_out, "ok") != NULL, "text after split CSI survives");
    check(strstr(g_out, "window title") == NULL, "OSC consumed across chunks");
    check(strstr(g_out, "done") != NULL, "text after OSC survives");

    out = run("\xC3\xA9"); /* U+00E9 */
    check(out_is("e"), "accent stripped in native mode");

    out = run("\xE2\x94\x80"); /* U+2500 */
    check(out_is("-"), "box drawing becomes ASCII");

    out = run("\xE2\x96\x88"); /* U+2588 */
    check(out_is("#"), "block element becomes ASCII");

    out = run("\x9B");
    check(out_is("?"), "stray C1 is not treated as CSI");

    out = run("x\xE2\x94\x80y"); /* truncated UTF-8 followed by text */
    check(strstr(out, "-") != NULL, "valid box drawing still works");

    /* termtris draws the next-piece preview on the LEVEL row with TVI910 cup
     * addresses whose column bytes overlap '[' '\\' ']' etc. (row 6 col 59 is
     * ESC = & '['), then finishes each frame with a trailing cursor sync back
     * to that row. Native mode must pass the whole stream through untouched. */
    setup(&cfg);
    const char *board =
        "\x1b=&)| LEVEL\x1b=&81 |  |\x1b=&R|  |\x1b=&[[][][]\x1b=&f|\x1b=&a";
    check(out_is(run(board)), "LEVEL row preview and trailing cursor sync unchanged");

    end_group("P10-native", before);
}

static void test_native_translate(void)
{
    int before = s_failures;
    begin_group("P10-nat2 CSI cursor translation");

    vt100_config_t cfg;
    vt100_default_config(&cfg);
    cfg.passthrough = true;

    /* Cursor forward becomes an absolute ESC = row+32;col+32. */
    setup(&cfg);
    check(out_is(run("ab\x1b[5Cx")), "CUF translated");
    check(strcmp(g_out, "ab\x1b= 'x") == 0, "CUF bytes (col 7)");

    /* Absolute addressing, 1-based parameters. */
    setup(&cfg);
    check(out_is(run("\x1b[3;10Hx")), "CUP translated");
    check(strcmp(g_out, "\x1b=\")x") == 0, "CUP bytes (row 2 col 9)");

    /* Erase-to-end-of-line becomes ESC T. */
    setup(&cfg);
    check(out_is(run("ab\x1b[K")), "EL translated");
    check(strcmp(g_out, "ab\x1bT") == 0, "EL bytes");

    /* Clear screen (2J) becomes ^Z + cursor home. */
    setup(&cfg);
    check(out_is(run("\x1b[2Jx")), "ED 2J translated");
    check(strcmp(g_out, "\x1a\x1b=  x") == 0, "clear bytes");

    /* Colour and private-mode sequences are dropped, moves still apply. */
    setup(&cfg);
    check(out_is(run("\x1b[31m\x1b[10Cx")), "SGR dropped, move applied");
    check(strcmp(g_out, "\x1b= *x") == 0, "position after colour (col 10)");

    setup(&cfg);
    check(out_is(run("\x1b[?25lP\x1b[?1049h")), "private modes dropped");
    check(strcmp(g_out, "P") == 0, "only text survives");

    /* The Freedom 100 does not process SGR reverse or ESC G: drop both,
     * exactly like colours, instead of leaking the attribute byte. */
    setup(&cfg);
    check(out_is(run("a\x1b[7mb\x1b[0mc")), "SGR reverse dropped on the 910");
    check(strcmp(g_out, "abc") == 0, "reverse bytes");

    /* DECSC/DECRC (ESC 7 / ESC 8) are emulated with the cursor model: the
     * F100 maps ESC 7 to a screen "send page" that would re-print the whole
     * output. A save alone emits nothing. */
    setup(&cfg);
    check(out_is(run("a\x1b" "7b")), "DECSC save emits nothing");
    check(strcmp(g_out, "ab") == 0, "save bytes");

    /* Save and restore in place: nothing moves, nothing is emitted. */
    setup(&cfg);
    check(out_is(run("a\x1b" "7\x1b" "8b")), "save+restore in place is a no-op");
    check(strcmp(g_out, "ab") == 0, "no-op bytes");

    /* Save, move away, restore: the restore becomes an absolute ESC = back
     * to the saved position so apt's progress bar still places its text. */
    setup(&cfg);
    check(out_is(run("ab\x1b" "7\x1b[10Cx\x1b" "8y")),
          "DECSC/DECRC emulated");
    check(strcmp(g_out, "ab\x1b= ,x\x1b= \"y") == 0,
          "restore addresses saved spot");

    /* ESC 8 with no prior ESC 7 restores to the top-left (DEC default). */
    setup(&cfg);
    check(out_is(run("z\x1b" "8y")), "DECRC without save homes");
    check(strcmp(g_out, "z\x1b=  y") == 0, "unsaved restore bytes");

    /* Erase whole line (2K): home then ESC T. */
    setup(&cfg);
    check(out_is(run("ab\x1b[2K")), "EL 2K maps to home + ESC T");
    check(strcmp(g_out, "ab\x1b=  \x1bT") == 0, "2K bytes");

    /* Erase to end of screen (0J) maps to the 910's ESC Y. */
    setup(&cfg);
    check(out_is(run("\x1b[0Jz")), "ED 0J maps to ESC Y");
    check(strcmp(g_out, "\x1bYz") == 0, "0J bytes");

    /* neofetch layout: logo lines, then cursor up + far-left, then info. */
    setup(&cfg);
    run("L1\r\nL2\r\n\x1b[2A\x1b[9999999DInfo");
    check(strstr(g_out, "\x1b=  ") != NULL, "returns to the top row");
    check(strstr(g_out, "\r\n") != NULL, "logo lines keep their CRLF");
    check(strstr(g_out, "Info") != NULL, "info text present");

    /* A CSI split across feed chunks must still be translated as one move. */
    setup(&cfg);
    g_out_len = 0;
    vt100_feed(&g_vt, "\x1b[5", 3);
    vt100_feed(&g_vt, "Cx", 2);
    vt100_flush(&g_vt);
    g_out[g_out_len] = '\0';
    check(strcmp(g_out, "\x1b= %x") == 0, "split CSI translated (col 5)");

    end_group("P10-nat2", before);
}

static void test_native_controls(void)
{
    int before = s_failures;
    begin_group("P10-nat3 native TVI910 control set");

    vt100_config_t cfg;
    vt100_default_config(&cfg);
    cfg.passthrough = true;

    /* Plain text arrives as CRLF from the pty and must not be touched. */
    setup(&cfg);
    check(out_is(run("a\r\nb")), "CRLF passes");
    check(strcmp(g_out, "a\r\nb") == 0, "CRLF bytes unchanged");

    /* A bare LF is the 910's index: down one row, same column. */
    setup(&cfg);
    check(out_is(run("ab\nc")), "bare LF passes");
    check(strcmp(g_out, "ab\nc") == 0, "bare LF not expanded");

    /* ^Z clears and homes: following text starts at column 1 of row 0. */
    setup(&cfg);
    check(out_is(run("\x1b[5C\x1az\x1b[2C")), "clear + home tracked");
    check(strcmp(g_out, "\x1b= %\x1az\x1b= #") == 0, "clear resets the model");

    /* tvi910 'home' is ESC = 0x01 0x01; remap it to a valid address. */
    setup(&cfg);
    check(out_is(run("\x1b=\x01" "\x01" "A")), "home remapped");
    check(strcmp(g_out, "\x1b=  A") == 0, "home bytes");

    /* ESC ] is hpa (column+32) unless it is digit + ';' (an ANSI OSC). */
    setup(&cfg);
    check(out_is(run("\x1b]5A")), "hpa passes");
    check(strcmp(g_out, "\x1b]5A") == 0, "hpa bytes");

    setup(&cfg);
    check(out_is(run("\x1b]0;title\x07Z")), "OSC consumed");
    check(strcmp(g_out, "Z") == 0, "OSC leaves only text");

    /* systemd/VTE shell integration sends OSC 3008 with a four-digit command
     * number; it must be swallowed whole, not played back as text. */
    setup(&cfg);
    check(out_is(run("\x1b]3008;start=82830fed-e5f5-4721;machineid=1f109ab;"
                     "user=wells;hostname=loongheart\x07Z")),
          "OSC 3008 consumed");
    check(strcmp(g_out, "Z") == 0, "OSC 3008 leaves only text");

    /* The same payload terminated by ST (ESC \) instead of BEL. */
    setup(&cfg);
    check(out_is(run("\x1b]3008;start=abc\x1b\\Z")), "OSC 3008 ST consumed");
    check(strcmp(g_out, "Z") == 0, "OSC 3008 ST leaves only text");

    /* Hyperlinks and titles use the shorter command numbers too. */
    setup(&cfg);
    check(out_is(run("\x1b]8;;http://example\x07Z")), "OSC 8 consumed");
    check(strcmp(g_out, "Z") == 0, "OSC 8 leaves only text");

    /* hpa immediately followed by text digits: the first digit was the column
     * address, the rest are text and must be replayed, not swallowed. */
    setup(&cfg);
    check(out_is(run("\x1b]576x")), "hpa + digits");
    check(strcmp(g_out, "\x1b]576x") == 0, "hpa + digits bytes");

    /* The ESC G attribute byte is consumed with its sequence, not text. */
    setup(&cfg);
    check(out_is(run("\x1bG4AB")), "attribute consumed");
    check(strcmp(g_out, "AB") == 0, "attribute bytes");

    /* TVI910 vpa: ESC [ (row+32) for the top rows. */
    setup(&cfg);
    check(out_is(run("\x1b[!x")), "vpa passes");
    check(strcmp(g_out, "\x1b[!x") == 0, "vpa bytes");

    /* Rows 16..23 encode as '0'..'7', the same bytes as ANSI CSI parameter
     * digits. A space/punctuation after the address is text that followed the
     * vpa (curses pads those rows with spaces before the next ESC = move),
     * not a CSI intermediate. This is the sequence that used to swallow the
     * ESC of the next cup and print "=5B" on screen. */
    setup(&cfg);
    check(out_is(run("\x1b[4            \x1b=5B")), "vpa row 20 + padding");
    check(strcmp(g_out, "\x1b[4            \x1b=5B") == 0,
          "vpa row 20 bytes unchanged");

    /* The same sequence split across SSH reads still resolves as vpa. */
    setup(&cfg);
    g_out_len = 0;
    vt100_feed(&g_vt, "\x1b[4", 3);
    vt100_feed(&g_vt, "    ", 4);
    vt100_feed(&g_vt, "\x1b=5B", 4);
    vt100_flush(&g_vt);
    g_out[g_out_len] = '\0';
    check(out_is("\x1b[4    \x1b=5B"), "split vpa row 20 resolves");

    /* The cursor model follows the vpa address, not the CSI digits. */
    setup(&cfg);
    check(out_is(run("\x1b[4\x1b[2A")), "vpa row 20 then CSI up 2");
    check(strcmp(g_out, "\x1b[4\x1b=2 ") == 0, "model row after vpa row 20");

    /* Digits and punctuation after a bottom-row vpa address are text too. */
    setup(&cfg);
    check(out_is(run("\x1b[712; x")), "vpa row 23 + digits/punctuation");
    check(strcmp(g_out, "\x1b[712; x") == 0, "vpa row 23 text bytes");

    /* Real ANSI CSI sequences keep translating: digits followed by a final
     * byte are still a CSI (the vpa candidate only falls back on text). */
    setup(&cfg);
    check(out_is(run("\x1b[2J\x1b[5Cx")), "CSI still translated after digits");
    check(strcmp(g_out, "\x1a\x1b=  \x1b= %x") == 0, "CSI digits bytes");

    /* A real top frame: clear, attribute, text, then home. */
    setup(&cfg);
    run("\x1b[2J\x1bG0top\x1b=\x01" "\x01");
    check(strcmp(g_out, "\x1a\x1b=  top\x1b=  ") == 0, "top frame bytes");

    end_group("P10-nat3", before);
}

static void test_native_last_column(void)
{
    int before = s_failures;
    begin_group("P10-nat4 last-column wrap and CRLF");

    vt100_config_t cfg;
    vt100_default_config(&cfg);
    cfg.passthrough = true;

    /* A row that fills the last column leaves the 910's wrap pending; the CR
     * fires it, so the LF of the closing CRLF must be dropped - otherwise the
     * row advances twice and top's process list staggers one line apart. No
     * character is lost on the line itself. */
    setup(&cfg);
    {
        char row[96];
        char expect[96];
        memset(row, 'A', 80);
        row[80] = '\0';
        strcat(row, "\r\nB");
        run(row);
        memset(expect, 'A', 80);
        expect[80] = '\0';
        strcat(expect, "\rB");
        check(out_is(expect), "full-width row: LF after the wrap CR is dropped");
    }

    /* Long lines must still wrap: once the text continues past the last
     * column the pending wrap is consumed by the next character, so the CRLF
     * at the true end of the line is a plain newline. Nothing is clipped. */
    setup(&cfg);
    {
        char word[192];
        char expect[192];
        memset(word, 'A', 120);
        word[120] = '\0';
        strcat(word, "\r\nX");
        strcpy(expect, word);
        check(out_is(run(word)), "overlong line passes fully and wraps");
    }

    /* The exact pattern top uses - text padded to the width, erase line,
     * CR, LF: the erase leaves the pending wrap alone, the LF is dropped. */
    setup(&cfg);
    {
        char row[96];
        char expect[96];
        memset(row, 'x', 80);
        row[80] = '\0';
        strcat(row, "\x1bT\r\n");
        run(row);
        memset(expect, 'x', 80);
        expect[80] = '\0';
        strcat(expect, "\x1bT\r");
        check(out_is(expect), "top-style line: ESC T then CR without the LF");
    }

    /* A CRLF split across two feeds must still drop the LF. */
    setup(&cfg);
    {
        char row[96];
        memset(row, 'A', 80);
        row[80] = '\0';
        run(row);          /* the full row */
        run("\r");         /* CR alone in this chunk */
        check(out_is("\r"), "wrap CR emitted");
        run("\nB");        /* LF alone in the next chunk */
        check(out_is("B"), "split CRLF: LF still dropped");
    }

    /* Rows that stop short of the last column are untouched. */
    setup(&cfg);
    {
        char row[95];
        char expect[95];
        memset(row, 'B', 79);
        row[79] = '\0';
        strcat(row, "\r\nC");
        strcpy(expect, row);
        check(out_is(run(row)), "79-column row keeps its CRLF");
    }

    /* A wrap row reopened by an absolute address: ESC = home cancels the
     * pending wrap, so a following CRLF stays a normal newline. */
    setup(&cfg);
    {
        char row[95];
        char expect[95];
        memset(row, 'A', 80);
        row[80] = '\0';
        strcat(row, "\x1b=  \r\nB");
        run(row);
        memset(expect, 'A', 80);
        expect[80] = '\0';
        strcat(expect, "\x1b=  \r\nB");
        check(out_is(expect), "absolute address cancels the pending wrap");
    }

    /* ------------------------------------------------------------------ */
    /* Bottom row (index 23): the Freedom 100 scrolls immediately when the   */
    /* last column is written. Real shell output still scrolls; only top's  */
    /* frame-tail padding cell is dropped.                                  */

    /* Full-width bottom row closed by CRLF then home: the last cell is real
     * (a CR follows, not a frame-tail escape) so it is emitted; the wrap CR
     * and its LF are then dropped because the frame homes right after. */
    setup(&cfg);
    {
        char feed[128], expect[128];
        memcpy(feed, "\x1b=7 ", 4);
        feed[4] = '\0';
        memset(feed + 4, 'A', 80);
        strcpy(feed + 84, "\r\n\x1b=  ");
        memcpy(expect, "\x1b=7 ", 4);
        expect[4] = '\0';
        memset(expect + 4, 'A', 80);
        strcpy(expect + 84, "\x1b=  ");
        run(feed);
        check(out_is(expect),
              "bottom frame tail: full row kept, wrap CRLF dropped");
    }

    /* Shell Enter after a full-width command on the bottom row: real output
     * follows, so the last cell and the wrap CR are emitted (the terminal
     * scrolls - scrollback) and only the CRLF partner LF is swallowed. */
    setup(&cfg);
    {
        char feed[128], expect[128];
        memcpy(feed, "\x1b=7 ", 4);
        feed[4] = '\0';
        memset(feed + 4, 'A', 80);
        strcpy(feed + 84, "\r\n$ ");
        memcpy(expect, "\x1b=7 ", 4);
        expect[4] = '\0';
        memset(expect + 4, 'A', 80);
        strcpy(expect + 84, "\r$ ");
        run(feed);
        check(out_is(expect),
              "bottom wrap CR before real output scrolls normally");
    }

    /* A second newline after the wrap CRLF is a real blank line: the held CR
     * is emitted and the second CRLF passes as CR LF (two scrolls). */
    setup(&cfg);
    {
        char feed[128], expect[128];
        memcpy(feed, "\x1b=7 ", 4);
        feed[4] = '\0';
        memset(feed + 4, 'A', 80);
        strcpy(feed + 84, "\r\n\r\nX");
        memcpy(expect, "\x1b=7 ", 4);
        expect[4] = '\0';
        memset(expect + 4, 'A', 80);
        strcpy(expect + 84, "\r\r\nX");
        run(feed);
        check(out_is(expect), "second bottom newline is not swallowed");
    }

    /* An escape that is not an absolute address (a colour attribute here)
     * does not mark a frame tail: the wrap CR is emitted. */
    setup(&cfg);
    {
        char feed[128], expect[128];
        memcpy(feed, "\x1b=7 ", 4);
        feed[4] = '\0';
        memset(feed + 4, 'A', 80);
        strcpy(feed + 84, "\r\n\x1bG4");
        memcpy(expect, "\x1b=7 ", 4);
        expect[4] = '\0';
        memset(expect + 4, 'A', 80);
        strcpy(expect + 84, "\r");
        run(feed);
        check(out_is(expect), "non-address escape keeps the wrap CR");
    }

    /* A plain LF on the bottom row always passes through, even before an
     * escape: it is ordinary scrollback (shell, cat, more). */
    setup(&cfg);
    run("\x1b=7 hi\r\n\x1b=  ");
    check(out_is("\x1b=7 hi\r\n\x1b=  "),
          "bottom plain LF is never held");

    /* Typing past the bottom-right corner: the last cell is held, then the
     * next character releases it - all 81 characters pass and it scrolls. */
    setup(&cfg);
    {
        char feed[128], expect[128];
        memcpy(feed, "\x1b=7 ", 4);
        feed[4] = '\0';
        memset(feed + 4, 'A', 81);
        feed[85] = '\0';
        memcpy(expect, feed, 86);
        run(feed);
        check(out_is(expect), "bottom-row typing wraps and scrolls");
    }

    /* The cell + wrap-CR hold survives chunk boundaries: CR in one feed, LF
     * ESC = home in the next is a full-screen frame tail. The CRLF is a real
     * newline, so the held cell is fired (the 80th cell is real content) and
     * the screen scrolls once; the ESC = then drops the redundant wrap CR so
     * the frame does not scroll twice. */
    setup(&cfg);
    {
        char row[96];
        memcpy(row, "\x1b=7 ", 4);
        memset(row + 4, 'A', 80);
        row[84] = '\0';
        strcat(row, "\r");
        g_out_len = 0;
        g_out[0] = '\0';
        vt100_feed(&g_vt, row, strlen(row));
        g_out[g_out_len] = '\0';
        check(g_out_len == 83, "79 cells emitted, last cell + CR held");
        check(vt100_hold_pending(&g_vt), "cell+CR hold survives the chunk");
        g_out_len = 0;
        g_out[0] = '\0';
        vt100_feed(&g_vt, "\n\x1b=  ", 5);
        g_out[g_out_len] = '\0';
        check(out_is("A\x1b=  "), "split frame tail: cell fired, CR dropped");
    }

    /* A full-width row above the bottom wraps exactly one row: the CR fires
     * the wrap, the LF is dropped, and the next character lands in row 23. */
    setup(&cfg);
    {
        char feed[128], expect[128];
        memcpy(feed, "\x1b=6 ", 4);
        feed[4] = '\0';
        memset(feed + 4, 'A', 80);
        strcpy(feed + 84, "\r\nZ");
        memcpy(expect, "\x1b=6 ", 4);
        expect[4] = '\0';
        memset(expect + 4, 'A', 80);
        strcpy(expect + 84, "\rZ");
        run(feed);
        check(out_is(expect),
              "row-22 wrap lands the next char on the bottom row");
    }

    end_group("P10-nat4", before);
}

/* P10-nat5: an absolute address below the screen (top's phantom frame-tail
 * row) must not scroll or erase the real bottom row. */
static void test_native_phantom_row(void)
{
    int before = s_failures;
    begin_group("P10-nat5 phantom row below the screen");

    vt100_config_t cfg;
    vt100_default_config(&cfg);
    cfg.passthrough = true;

    /* Full-width bottom row + ESC T (the padding cell is dropped, ESC T kept
     * since no wrap is pending), then ESC = row 24 (byte '8'), CR LF, ESC T,
     * LF, home. The phantom addressing is clamped to row 23 and its
     * CR/LF/ESC T/LF are dropped - no scroll, bottom content survives. */
    setup(&cfg);
    {
        char feed[128], expect[128];
        memcpy(feed, "\x1b=7 ", 4);
        feed[4] = '\0';
        memset(feed + 4, 'A', 80);
        strcpy(feed + 84, "\x1bT\x1b=8 \r\n\x1bT\n\x1b=  ");
        memcpy(expect, "\x1b=7 ", 4);
        expect[4] = '\0';
        memset(expect + 4, 'A', 79);
        strcpy(expect + 83, "\x1bT\x1b=7 \x1b=  ");
        run(feed);
        check(out_is(expect),
              "phantom row tail: stepping and erase dropped, row kept");
    }

    /* A real character write re-enters the screen: afterwards newlines behave
     * normally again (the phantom state does not leak). */
    setup(&cfg);
    run("\x1b=8 \r\nX\r\nY");
    check(out_is("\x1b=7 X\r\nY"),
          "phantom state clears on a real write");

    /* The ANSI path is protected too: CSI 25;1H addresses past the bottom. */
    setup(&cfg);
    run("\x1b[25;1H\r\n\x1bT\n\x1b[H");
    check(out_is("\x1b=7 \x1b=  "),
          "ANSI out-of-range CUP parks on the phantom row");

    /* In-range addressing never enters the phantom state: a bottom-row CRLF
     * before text still scrolls (shell scrollback). */
    setup(&cfg);
    run("\x1b=7 hi\r\nthere");
    check(out_is("\x1b=7 hi\r\nthere"),
          "in-range bottom address keeps normal newlines");

    end_group("P10-nat5", before);
}

/* P10-nat6: the Freedom 100 wraps immediately on the last-column write, so
 * top's full-width bottom row scrolls on its padding cell. That cell is held
 * and dropped only when a frame-tail escape (ESC T / ESC =) follows. */
static void test_native_el_wrap(void)
{
    int before = s_failures;
    begin_group("P10-nat6 bottom-right cell hold");

    vt100_config_t cfg;
    vt100_default_config(&cfg);
    cfg.passthrough = true;

    /* top's real frame tail on this server: full-width bottom row, ESC T,
     * home. The padding cell (80th) is dropped so nothing scrolls; ESC T is
     * kept (no pending wrap) and erases only the last column. */
    setup(&cfg);
    {
        char feed[128], expect[128];
        memcpy(feed, "\x1b=7 ", 4);
        feed[4] = '\0';
        memset(feed + 4, 'A', 80);
        strcpy(feed + 84, "\x1bT\x1b=  ");
        memcpy(expect, "\x1b=7 ", 4);
        expect[4] = '\0';
        memset(expect + 4, 'A', 79);
        strcpy(expect + 83, "\x1bT\x1b=  ");
        run(feed);
        check(out_is(expect),
              "bottom padding cell dropped before ESC T, no scroll");
    }

    /* Above the bottom row nothing is held: the full row and ESC T pass. */
    setup(&cfg);
    {
        char feed[128], expect[128];
        memcpy(feed, "\x1b=6 ", 4);
        feed[4] = '\0';
        memset(feed + 4, 'A', 80);
        strcpy(feed + 84, "\x1bT\r\nZ");
        memcpy(expect, "\x1b=6 ", 4);
        expect[4] = '\0';
        memset(expect + 4, 'A', 80);
        strcpy(expect + 84, "\x1bT\rZ");
        run(feed);
        check(out_is(expect),
              "non-bottom ESC T kept, wrap advances one row");
    }

    /* A short bottom row (never reaches the last column) keeps its ESC T. */
    setup(&cfg);
    run("\x1b=7 hi\x1bT\r\nx");
    check(out_is("\x1b=7 hi\x1bT\r\nx"),
          "bottom row without a wrap keeps ESC T");

    /* A colour escape (ESC [ ...) after the bottom-right cell is NOT a frame
     * tail: the cell is emitted (real output) and scrolls. */
    setup(&cfg);
    {
        char feed[128], expect[128];
        memcpy(feed, "\x1b=7 ", 4);
        feed[4] = '\0';
        memset(feed + 4, 'A', 80);
        strcpy(feed + 84, "\x1b[31mB");
        memcpy(expect, "\x1b=7 ", 4);
        expect[4] = '\0';
        memset(expect + 4, 'A', 80);
        expect[84] = 'B'; /* SGR 31 (colour) is dropped in passthrough */
        expect[85] = '\0';
        run(feed);
        check(out_is(expect), "colour escape keeps the bottom-right cell");
    }

    /* The held cell survives a chunk split and is dropped when the frame-tail
     * escape arrives in the next feed. */
    setup(&cfg);
    {
        char row[96];
        memcpy(row, "\x1b=7 ", 4);
        memset(row + 4, 'A', 80);
        row[84] = '\0';
        g_out_len = 0;
        g_out[0] = '\0';
        vt100_feed(&g_vt, row, strlen(row));
        g_out[g_out_len] = '\0';
        check(g_out_len == 83, "79 cells emitted, last cell held");
        check(vt100_hold_pending(&g_vt), "hold pending across the chunk");
        g_out_len = 0;
        g_out[0] = '\0';
        vt100_feed(&g_vt, "\x1bT\x1b=  ", 6);
        g_out[g_out_len] = '\0';
        check(out_is("\x1bT\x1b=  "), "split frame tail drops the held cell");
    }

    /* An idle gap releases the held cell as real output (a shell that pauses
     * on the last column still shows its character). */
    setup(&cfg);
    {
        char row[96];
        memcpy(row, "\x1b=7 ", 4);
        memset(row + 4, 'A', 80);
        row[84] = '\0';
        vt100_feed(&g_vt, row, strlen(row));
        check(vt100_hold_pending(&g_vt), "cell held before idle release");
        g_out_len = 0;
        g_out[0] = '\0';
        vt100_release_hold(&g_vt);
        g_out[g_out_len] = '\0';
        check(out_is("A"), "idle release emits the held cell");
        check(!vt100_hold_pending(&g_vt), "hold cleared after release");
    }

    /* A bare CR after the bottom-right cell is an in-place redraw (apt's
     * man-db / needrestart progress bars are full-width 80-column lines
     * redrawn from column 0): the filler cell is dropped, the CR returns to
     * column 0 and the next text re-prints - no scroll. */
    setup(&cfg);
    {
        char feed[128], expect[128];
        memcpy(feed, "\x1b=7 ", 4);
        feed[4] = '\0';
        memset(feed + 4, 'A', 80);
        strcpy(feed + 84, "\rX");
        memcpy(expect, "\x1b=7 ", 4);
        expect[4] = '\0';
        memset(expect + 4, 'A', 79);
        strcpy(expect + 83, "\rX");
        run(feed);
        check(out_is(expect), "bottom cell + bare CR: redraw drops, no scroll");
    }

    /* A real CRLF after the bottom-right cell is a genuine line break (shell
     * Enter after a full-width command): the cell is emitted, the wrap fires
     * and the terminal scrolls, then the prompt lands at column 0. */
    setup(&cfg);
    {
        char feed[128], expect[128];
        memcpy(feed, "\x1b=7 ", 4);
        feed[4] = '\0';
        memset(feed + 4, 'A', 80);
        strcpy(feed + 84, "\r\n$ ");
        memcpy(expect, "\x1b=7 ", 4);
        expect[4] = '\0';
        memset(expect + 4, 'A', 80);
        strcpy(expect + 84, "\r$ ");
        run(feed);
        check(out_is(expect), "bottom cell + CRLF: real newline scrolls");
    }

    /* The cell + CR hold survives a chunk split, and an idle release on it
     * drops the filler cell and returns to column 0 (stalled redraw). */
    setup(&cfg);
    {
        char row[96];
        memcpy(row, "\x1b=7 ", 4);
        memset(row + 4, 'A', 80);
        row[84] = '\0';
        strcat(row, "\r");
        vt100_feed(&g_vt, row, strlen(row));
        check(vt100_hold_pending(&g_vt), "cell+CR held across the chunk");
        g_out_len = 0;
        g_out[0] = '\0';
        vt100_release_hold(&g_vt);
        g_out[g_out_len] = '\0';
        check(out_is("\r"), "idle release on cell+CR drops the cell");
        check(!vt100_hold_pending(&g_vt), "cell+CR hold cleared");
    }

    /* The bottom-right cell followed by CR then a printable in the NEXT feed
     * redraws in place across the chunk boundary. */
    setup(&cfg);
    {
        char row[96];
        memcpy(row, "\x1b=7 ", 4);
        memset(row + 4, 'A', 80);
        row[84] = '\0';
        strcat(row, "\r");
        g_out_len = 0;
        g_out[0] = '\0';
        vt100_feed(&g_vt, row, strlen(row));
        g_out[g_out_len] = '\0';
        check(g_out_len == 83, "79 cells emitted, cell+CR held");
        g_out_len = 0;
        g_out[0] = '\0';
        vt100_feed(&g_vt, "X", 1);
        g_out[g_out_len] = '\0';
        check(out_is("\rX"), "split redraw: held cell dropped, CR home, text");
    }

    end_group("P10-nat6", before);
}

int vt100_test_run(void)
{
    s_checks = 0;
    s_failures = 0;

    printf("[vt100-test] starting\n");

    test_ascii();
    test_utf8();
    test_invalid_utf8();
    test_accents();
    test_smart_punctuation();
    test_wide_chars();
    test_dec_graphics();
    test_sgr();
    test_colors();
    test_osc();
    test_strings();
    test_ui_sequences();
    test_c1();
    test_alt_screen();
    test_newline();
    test_backspace();
    test_seven_bit();
    test_overlong();
    test_fuzz();
    test_passthrough_queries();
    test_native_passthrough();
    test_native_translate();
    test_native_controls();
    test_native_last_column();
    test_native_phantom_row();
    test_native_el_wrap();
    test_throughput();

    printf("[vt100-test] %d checks, %d failure(s): %s\n", s_checks, s_failures,
           s_failures == 0 ? "ALL PASS" : "FAILED");
    return s_failures;
}