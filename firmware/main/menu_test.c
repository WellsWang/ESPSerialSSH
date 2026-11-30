/*
 * Unit tests for the text menu (P3-T01 .. P3-T12).
 *
 * Pure C: the menu renders into a character grid, so the tests inspect the grid
 * instead of scraping ANSI output. Buildable on a PC:
 *
 *     cc -o test_menu main/menu.c main/config.c main/menu_test.c -I main
 */

#include "menu.h"

#include <stdio.h>
#include <string.h>

#include "config.h"

static int s_checks;
static int s_failures;

static menu_t g_menu;
static menu_screen_t g_screen;
static menu_screen_t g_prev;
static char g_ansi[16384];

static int g_save_calls;
static int g_reset_calls;
static bool g_save_result = true;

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
    printf("[menu-test] %s\n", name);
}

static void end_group(const char *id, int failures_before)
{
    printf("[menu-test] %s: %s\n", id,
           (s_failures - failures_before) == 0 ? "PASS" : "FAIL");
}

static bool test_save(const app_config_t *cfg, void *ctx)
{
    (void)cfg;
    (void)ctx;
    g_save_calls++;
    return g_save_result;
}

static bool test_reset(void *ctx)
{
    (void)ctx;
    g_reset_calls++;
    return true;
}

static void make_config(app_config_t *cfg)
{
    config_set_defaults(cfg);
    snprintf(cfg->wifi.ssid, sizeof(cfg->wifi.ssid), "lab-net");
    snprintf(cfg->wifi.password, sizeof(cfg->wifi.password), "wifi-secret-1");
    snprintf(cfg->wifi.ip, sizeof(cfg->wifi.ip), "192.168.1.50");
    snprintf(cfg->wifi.netmask, sizeof(cfg->wifi.netmask), "255.255.255.0");
    snprintf(cfg->wifi.gateway, sizeof(cfg->wifi.gateway), "192.168.1.1");
    cfg->wifi.dhcp = false;
    snprintf(cfg->ssh.host, sizeof(cfg->ssh.host), "server.example.org");
    snprintf(cfg->ssh.username, sizeof(cfg->ssh.username), "console");
    snprintf(cfg->ssh.password, sizeof(cfg->ssh.password), "ssh-secret-99");
}

static void start(uint32_t now_ms)
{
    app_config_t cfg;
    make_config(&cfg);

    g_save_calls = 0;
    g_reset_calls = 0;
    g_save_result = true;

    menu_init(&g_menu, &cfg, now_ms);
    g_menu.save_cb = test_save;
    g_menu.reset_cb = test_reset;
    menu_render(&g_menu, &g_screen);
}

static bool press(int key, uint32_t now_ms)
{
    bool redraw = menu_handle_key(&g_menu, key, now_ms);
    menu_render(&g_menu, &g_screen);
    return redraw;
}

static bool press_str(const char *text, uint32_t now_ms)
{
    bool redraw = false;
    for (size_t i = 0; text[i]; i++) {
        redraw |= press((unsigned char)text[i], now_ms);
    }
    return redraw;
}

static void row_text(const menu_screen_t *screen, int row, char *out, size_t cap)
{
    int n = screen->cols < MENU_COLS_MAX ? screen->cols : MENU_COLS_MAX;
    int i;
    for (i = 0; i < n; i++) {
        char c = screen->text[row][i];
        out[i] = c ? c : ' ';
    }
    while (i > 0 && out[i - 1] == ' ') {
        i--;
    }
    out[i] = '\0';
    (void)cap;
}

static bool screen_contains(const menu_screen_t *screen, const char *needle)
{
    char line[MENU_COLS_MAX + 1];
    for (int row = 0; row < MENU_ROWS; row++) {
        row_text(screen, row, line, sizeof(line));
        if (strstr(line, needle) != NULL) {
            return true;
        }
    }
    return false;
}

static bool all_ascii(const menu_screen_t *screen)
{
    for (int row = 0; row < MENU_ROWS; row++) {
        for (int col = 0; col < screen->cols; col++) {
            unsigned char c = (unsigned char)screen->text[row][col];
            if (c != 0 && (c < 0x20 || c > 0x7E)) {
                return false;
            }
        }
    }
    return true;
}

static bool rows_fit(const menu_screen_t *screen)
{
    for (int row = 0; row < MENU_ROWS; row++) {
        for (int col = screen->cols; col < MENU_COLS_MAX; col++) {
            if (screen->text[row][col] != 0) {
                return false;
            }
        }
    }
    return true;
}

static bool buffer_contains(const char *buf, size_t len, const char *needle,
                            size_t needle_len)
{
    if (needle_len == 0 || len < needle_len) {
        return false;
    }
    for (size_t i = 0; i + needle_len <= len; i++) {
        if (memcmp(buf + i, needle, needle_len) == 0) {
            return true;
        }
    }
    return false;
}

static bool buffer_has_csi(const char *buf, size_t len)
{
    for (size_t i = 0; i + 1 < len; i++) {
        if (buf[i] == 0x1B && buf[i + 1] == '[') {
            return true;
        }
    }
    return false;
}

/* -------------------------------------------------------------------------- */
/* Tests                                                                      */
/* -------------------------------------------------------------------------- */

static void test_main_screen(void)
{
    int before = s_failures;
    begin_group("P3-T01 main menu fits 80x24");

    start(1000);

    check(g_screen.cols == 80, "screen width comes from the config");
    check(screen_contains(&g_screen, "ESPSerialSSH"), "title visible");
    check(screen_contains(&g_screen, "Network"), "Network entry visible");
    check(screen_contains(&g_screen, "Diagnostics"), "Diagnostics entry visible");
    check(screen_contains(&g_screen, "Save & exit"), "Save entry visible");
    check(screen_contains(&g_screen, "Discard & exit"), "Discard entry visible");
    check(screen_contains(&g_screen, "0) Discard & exit"),
          "Discard uses number 0");
    check(all_ascii(&g_screen), "screen is pure ASCII");
    check(rows_fit(&g_screen), "nothing is written past column 80");

    end_group("P3-T01", before);
}

static void test_navigation(void)
{
    int before = s_failures;
    begin_group("P3-T02/T03 digits, arrows, Esc, Backspace");

    start(1000);

    /* Digit selects, Enter activates (P3-T02). */
    press('2', 1100);
    check(g_menu.selected == 1, "digit 2 selects the SSH entry");
    press(MENU_KEY_ENTER, 1200);
    check(g_menu.page == 1, "Enter opens the SSH page");
    check(screen_contains(&g_screen, "Host"), "SSH page renders its fields");

    /* Arrows move the selection (P3-T03). */
    int start_index = g_menu.selected;
    press(MENU_KEY_DOWN, 1300);
    check(g_menu.selected == start_index + 1, "Down moves the selection");
    press(MENU_KEY_UP, 1400);
    check(g_menu.selected == start_index, "Up moves it back");

    /* Esc returns to the main menu. */
    press(MENU_KEY_ESC, 1500);
    check(g_menu.page == -1, "Esc returns to the main menu");

    /* Backspace edits (P3-T03). */
    press('1', 1600);
    press(MENU_KEY_ENTER, 1650); /* open the Network page */
    press(MENU_KEY_ENTER, 1700); /* start editing the SSID */
    check(g_menu.state == MENU_STATE_EDIT, "Enter starts editing the SSID");
    size_t original = g_menu.edit_len;
    press('Z', 1800);
    check(g_menu.edit_len == original + 1, "typing appends");
    press(MENU_KEY_BACKSPACE, 1900);
    check(g_menu.edit_len == original, "Backspace removes the last character");
    press(MENU_KEY_ESC, 2000);
    check(g_menu.state == MENU_STATE_PAGE, "Esc leaves edit mode");
    check(!menu_has_unsaved(&g_menu), "cancelling an edit keeps the draft clean");

    end_group("P3-T02/T03", before);
}

static void test_password_mask(void)
{
    int before = s_failures;
    begin_group("P3-T04 password is masked");

    start(1000);

    press('2', 1100);            /* SSH page */
    press(MENU_KEY_ENTER, 1200);
    press('4', 1300);            /* Password is item 4 */
    press(MENU_KEY_ENTER, 1400);
    check(g_menu.state == MENU_STATE_EDIT, "password field enters edit mode");

    /* The typed text must not appear on screen while editing... */
    press_str("newsecret", 1500);
    check(!screen_contains(&g_screen, "newsecret"),
          "typed password is never echoed");

    press(MENU_KEY_ENTER, 1600);
    check(g_menu.state == MENU_STATE_PAGE, "Enter commits the password");
    check(screen_contains(&g_screen, "********"), "stored password shows a mask");
    check(!screen_contains(&g_screen, "newsecret"), "plaintext is not rendered");

    end_group("P3-T04", before);
}

static void test_validation(void)
{
    int before = s_failures;
    begin_group("P3-T05 invalid value keeps the editor open");

    start(1000);

    press('1', 1100);            /* Network */
    press(MENU_KEY_ENTER, 1200);
    press('4', 1300);            /* IP address */
    press(MENU_KEY_ENTER, 1400);
    check(g_menu.state == MENU_STATE_EDIT, "IP field enters edit mode");

    while (g_menu.edit_len > 0) {
        press(MENU_KEY_BACKSPACE, 1450);
    }
    press_str("999.1.1.1", 1500);
    press(MENU_KEY_ENTER, 1600);

    check(g_menu.state == MENU_STATE_EDIT, "editor stays open after an error");
    check(strstr(g_menu.status, "not valid IPv4") != NULL,
          "the error names the field problem");
    check(strcmp(g_menu.draft.wifi.ip, "192.168.1.50") == 0,
          "the previous value is restored");

    /* A valid value commits. */
    press(MENU_KEY_ESC, 1700);
    press(MENU_KEY_ENTER, 1800);
    while (g_menu.edit_len > 0) {
        press(MENU_KEY_BACKSPACE, 1850);
    }
    press_str("10.0.0.9", 1900);
    press(MENU_KEY_ENTER, 2000);
    check(g_menu.state == MENU_STATE_PAGE, "valid value leaves the editor");
    check(strcmp(g_menu.draft.wifi.ip, "10.0.0.9") == 0, "valid value is stored");
    check(g_menu.status[0] == '\0', "status is cleared after a good edit");

    end_group("P3-T05", before);
}

static void test_save_and_discard(void)
{
    int before = s_failures;
    begin_group("P3-T06/T07 save and discard");

    start(1000);

    /* Change something (toggle the LED on the System page). */
    press('4', 1100);
    press(MENU_KEY_ENTER, 1200);
    press('4', 1300);            /* Status LED */
    press(MENU_KEY_ENTER, 1400);
    check(menu_has_unsaved(&g_menu), "toggle marks the draft as modified");
    check(screen_contains(&g_screen, "modified"), "header shows 'modified'");

    /* Save & exit -> confirm dialog -> Y */
    press(MENU_KEY_ESC, 1500);
    check(g_menu.page == -1, "back on the main menu");
    press('8', 1600);
    press(MENU_KEY_ENTER, 1700);
    check(g_menu.state == MENU_STATE_CONFIRM, "save asks for confirmation");
    check(screen_contains(&g_screen, "Save the configuration?"),
          "confirmation dialog is rendered");

    press('y', 1800);
    check(g_save_calls == 1, "save callback ran once");
    check(!menu_has_unsaved(&g_menu), "draft matches the saved copy");
    check(screen_contains(&g_screen, "Configuration saved"), "success message shown");

    check(!menu_wants_exit(&g_menu), "the message is visible before exiting");
    menu_tick(&g_menu, 1800 + 1200);
    check(menu_wants_exit(&g_menu), "menu exits after the message delay");

    /* Discard path. */
    start(1000);
    press('4', 1100);
    press(MENU_KEY_ENTER, 1200);
    press('4', 1300);
    press(MENU_KEY_ENTER, 1400);
    check(menu_has_unsaved(&g_menu), "modified again");

    press(MENU_KEY_ESC, 1500);
    press('0', 1600);
    press(MENU_KEY_ENTER, 1700);
    check(g_menu.state == MENU_STATE_CONFIRM, "discard asks for confirmation");
    check(screen_contains(&g_screen, "Discard unsaved changes"),
          "discard dialog is rendered");

    press('n', 1800);
    check(g_menu.state == MENU_STATE_MAIN, "N cancels the dialog");
    check(menu_has_unsaved(&g_menu), "cancelling keeps the changes");

    press('0', 1900);
    press(MENU_KEY_ENTER, 2000);
    press('y', 2100);
    check(!menu_has_unsaved(&g_menu), "discard restores the saved copy");
    menu_tick(&g_menu, 2100 + 800);
    check(menu_wants_exit(&g_menu), "discard exits the menu");

    end_group("P3-T06/T07", before);
}

static void test_timeout(void)
{
    int before = s_failures;
    begin_group("P3-T08 idle timeout discards changes");

    app_config_t cfg;
    make_config(&cfg);
    cfg.system.menu_timeout_sec = 60;
    g_save_calls = 0;
    menu_init(&g_menu, &cfg, 1000);

    /* Make an unsaved change so the discard is visible. */
    menu_handle_key(&g_menu, '4', 2000);
    menu_handle_key(&g_menu, MENU_KEY_ENTER, 2100);
    menu_handle_key(&g_menu, '4', 2200);
    menu_handle_key(&g_menu, MENU_KEY_ENTER, 2300);
    check(menu_has_unsaved(&g_menu), "change made before the timeout");

    check(!menu_tick(&g_menu, 2300 + 59999), "no timeout before 60 s");
    check(menu_tick(&g_menu, 2300 + 60000), "timeout fires at 60 s");
    check(!menu_has_unsaved(&g_menu), "changes are discarded");
    check(strstr(g_menu.status, "timed out") != NULL, "timeout is reported");

    menu_tick(&g_menu, 2300 + 60000 + 900);
    check(menu_wants_exit(&g_menu), "menu exits after the message");

    end_group("P3-T08", before);
}

static void test_ascii_and_ansi(void)
{
    int before = s_failures;
    begin_group("P3-T10 ASCII-only output and monochrome ANSI");

    start(1000);

    check(all_ascii(&g_screen), "main page renders ASCII only");
    check(rows_fit(&g_screen), "main page fits the 80 column width");

    for (int page = 0; page < 5; page++) {
        press((char)('1' + page), 2000);
        press(MENU_KEY_ENTER, 2100);
        check(all_ascii(&g_screen), "page renders ASCII only");
        check(rows_fit(&g_screen), "page fits the 80 column width");
        press(MENU_KEY_ESC, 2200);
        check(g_menu.page == -1, "back on the main menu");
    }

    size_t written = 0;
    check(menu_screen_to_ansi(&g_screen, g_ansi, sizeof(g_ansi), &written),
          "screen converts to ANSI");
    check(written > 0 && written < sizeof(g_ansi), "ANSI size is sane");

    /* Only reverse video (SGR 7 / 27) is allowed; no colour, no OSC. */
    bool only_mono = true;
    for (size_t i = 0; i < written; i++) {
        if (g_ansi[i] == '\x1b') {
            if (i + 1 >= written || g_ansi[i + 1] != '[') {
                only_mono = false;
                break;
            }
            int code = 0;
            size_t j = i + 2;
            while (j < written && g_ansi[j] >= '0' && g_ansi[j] <= '9') {
                code = code * 10 + (g_ansi[j] - '0');
                j++;
            }
            char final = (j < written) ? g_ansi[j] : '\0';
            if (final == 'm' && code != 7 && code != 27 && code != 0) {
                only_mono = false;
                break;
            }
            if (final == 'm' && code >= 30 && code <= 49) {
                only_mono = false;
                break;
            }
        }
    }
    check(only_mono, "no colour escape sequences are emitted");
    check(strstr(g_ansi, "\x1b[7m") != NULL, "reverse video is used for the banner");

    end_group("P3-T10", before);
}

static void test_wide_screen(void)
{
    int before = s_failures;
    begin_group("P3-T12 132x24 layout");

    app_config_t cfg;
    make_config(&cfg);
    cfg.serial.columns = 132;
    menu_init(&g_menu, &cfg, 1000);
    menu_render(&g_menu, &g_screen);

    check(g_screen.cols == 132, "132 column grid is used");
    check(screen_contains(&g_screen, "Network"), "entries still render");
    check(screen_contains(&g_screen, "192.168.1.50") == false,
          "main page does not show values");
    check(rows_fit(&g_screen), "nothing is written past column 132");
    check(all_ascii(&g_screen), "wide screen is still ASCII");

    /* Long values must not be truncated away on the SSH page. */
    press('2', 1100);
    press(MENU_KEY_ENTER, 1200);
    check(screen_contains(&g_screen, "server.example.org"),
          "long SSH host is shown in full at 132 columns");

    end_group("P3-T12", before);
}

static void test_toggles_and_enums(void)
{
    int before = s_failures;
    begin_group("P3 extras: toggle, enum cycle, numeric range");

    start(1000);

    /* Boolean toggle. */
    press('4', 1100);
    press(MENU_KEY_ENTER, 1200);
    press('4', 1300);
    bool before_led = g_menu.draft.system.led_enabled;
    press(MENU_KEY_ENTER, 1400);
    check(g_menu.draft.system.led_enabled != before_led, "bool toggles");

    /* Enum cycle: baud 9600 -> 19200 and a reboot hint. */
    press(MENU_KEY_ESC, 1500);
    press('3', 1600);
    press(MENU_KEY_ENTER, 1700);
    press('1', 1800);
    press(MENU_KEY_ENTER, 1900);
    check(g_menu.draft.serial.baud == 19200, "enum advances to 19200");
    check(strstr(g_menu.status, "reboot") != NULL, "reboot hint is shown");

    /* Numeric range: port 70000 is rejected. */
    press(MENU_KEY_ESC, 2000);
    press('2', 2100);
    press(MENU_KEY_ENTER, 2200);
    press('2', 2300);
    press(MENU_KEY_ENTER, 2400);
    check(g_menu.state == MENU_STATE_EDIT, "port editor opens");
    while (g_menu.edit_len > 0) {
        press(MENU_KEY_BACKSPACE, 2450);
    }
    press_str("70000", 2500);
    press(MENU_KEY_ENTER, 2600);
    check(g_menu.state == MENU_STATE_EDIT, "out-of-range port keeps the editor");
    check(strstr(g_menu.status, "1-65535") != NULL, "range is reported");
    check(g_menu.draft.ssh.port == 22, "port keeps its previous value");

    end_group("P3-extras", before);
}

static int diff_rows(size_t *bytes)
{
    size_t written = 0;
    int rows = 0;
    if (!menu_screen_diff(&g_prev, &g_screen, g_ansi, sizeof(g_ansi), &written,
                          &rows)) {
        return -1;
    }
    if (bytes != NULL) {
        *bytes = written;
    }
    return rows;
}

static void test_partial_refresh(void)
{
    int before = s_failures;
    begin_group("P3 partial refresh: only changed rows are transmitted");

    start(1000);

    /* Moving the selection changes the old and the new highlighted row. */
    g_prev = g_screen;
    press(MENU_KEY_DOWN, 1100);
    size_t bytes = 0;
    int rows = diff_rows(&bytes);
    check(rows == 2, "selection move repaints two rows");
    check(bytes > 0 && bytes < 700, "two rows cost a few hundred bytes");

    /* Open the SSID editor on the Network page. */
    press('1', 1200);
    press(MENU_KEY_ENTER, 1300);
    press(MENU_KEY_ENTER, 1400);
    check(g_menu.state == MENU_STATE_EDIT, "SSID editor is open");

    /* Typing only touches the edited row (the draft, and therefore the
     * 'modified' marker, changes on commit). */
    g_prev = g_screen;
    press('X', 1500);
    rows = diff_rows(&bytes);
    check(rows == 1, "typing repaints the edited row only");
    check(bytes > 0 && bytes < 300, "one row costs under 300 bytes");

    g_prev = g_screen;
    press('Y', 1600);
    rows = diff_rows(&bytes);
    check(rows == 1, "following characters repaint one row only");

    /* Committing writes the draft, so the banner gains 'modified'. */
    g_prev = g_screen;
    press(MENU_KEY_ENTER, 1700);
    rows = diff_rows(&bytes);
    check(rows == 2, "commit repaints banner and row");

    /* An unchanged frame must not produce any output at all. */
    g_prev = g_screen;
    rows = diff_rows(&bytes);
    check(rows == 0, "unchanged screen emits no rows");
    check(bytes == 0, "unchanged screen emits no bytes");

    /* Forced full repaint (Ctrl+L). */
    size_t written = 0;
    int full_rows = 0;
    check(menu_screen_diff(NULL, &g_screen, g_ansi, sizeof(g_ansi), &written,
                           &full_rows),
          "forced full redraw succeeds");
    check(full_rows == MENU_ROWS, "full redraw sends all 24 rows");
    /* Empty rows are a short CUP+EL, so the whole frame is a few hundred
     * bytes, still several times a single row update. */
    check(written > 400, "full redraw is much larger than a row update");

    end_group("P3-partial", before);
}

static void test_logs_and_counters(void)
{
    int before = s_failures;
    begin_group("P9-T01/T03/T05 diagnostics, counters and log page");

    start(1000);

    /* Diagnostics: counters and the stored host key fingerprint. */
    g_menu.uart_overflow = 1;
    g_menu.uart_frame = 2;
    g_menu.uart_parity = 3;
    g_menu.vt_utf8 = 4;
    g_menu.vt_sequences = 5;
    snprintf(g_menu.hostkey, sizeof(g_menu.hostkey), "SHA256:TESTFINGERPRINT");

    press('5', 1100);
    press(MENU_KEY_ENTER, 1200);
    check(screen_contains(&g_screen, "UART1 errors"), "UART error row present");
    check(screen_contains(&g_screen, "ovf 1 frame 2 parity 3"),
          "UART counters rendered");
    check(screen_contains(&g_screen, "utf8 replaced 4"),
          "VT100 counters rendered");
    press(MENU_KEY_ESC, 1300);

    press('2', 1400);
    press(MENU_KEY_ENTER, 1500);
    check(screen_contains(&g_screen, "SHA256:TESTFINGERPRINT"),
          "host key fingerprint shown");
    check(screen_contains(&g_screen, "Forget host key"),
          "forget action present");
    press(MENU_KEY_ESC, 1600);

    /* Log page: 32-line ring content is rendered newest first. */
    start(1000);
    for (int i = 0; i < 5; i++) {
        snprintf(g_menu.log_lines[i], MENU_LOG_WIDTH, "log line %d: event", i);
    }
    g_menu.log_count = 5;

    press('6', 1100);
    press(MENU_KEY_ENTER, 1200);
    check(g_menu.state == MENU_STATE_LOGS, "Logs opens");
    check(screen_contains(&g_screen, "Logs"), "log page title");
    check(screen_contains(&g_screen, "log line 0: event"), "first line shown");

    press(MENU_KEY_UP, 1300);
    check(g_menu.log_offset == 1, "Up scrolls to older lines");
    press(MENU_KEY_DOWN, 1400);
    check(g_menu.log_offset == 0, "Down scrolls back");
    press(MENU_KEY_ESC, 1500);
    check(g_menu.state == MENU_STATE_MAIN, "Esc leaves the log page");

    /* Empty ring must still render something sane. */
    g_menu.log_count = 0;
    press('6', 1600);
    press(MENU_KEY_ENTER, 1700);
    check(screen_contains(&g_screen, "No log lines yet"),
          "empty log page has a hint");
    press(MENU_KEY_ESC, 1800);

    end_group("P9-T01/T03/T05", before);
}

static void test_tv910_profile(void)
{
    int before = s_failures;
    begin_group("P10 terminal profile rendering and keys");

    start(1000);
    const term_profile_t *tv = term_profile_get(TERM_PROFILE_TV910);
    menu_set_profile(&g_menu, tv);
    menu_render(&g_menu, &g_screen);

    check(g_screen.cols == 80, "TVI910 forces 80 columns");
    check(screen_contains(&g_screen, "[TV910]"), "banner shows the active mode");
    check(screen_contains(&g_screen, "Ctrl+R"), "TVI910 repaint hint");

    size_t written = 0;
    int rows = 0;
    check(menu_screen_diff_ex(tv, NULL, &g_screen, g_ansi, sizeof(g_ansi),
                              &written, &rows),
          "TVI910 full redraw fits");
    check(rows == MENU_ROWS, "TVI910 redraws every row");
    check(g_ansi[0] == 0x1A, "TVI910 starts with ^Z");
    check(buffer_contains(g_ansi, written, "\x1b=", 2),
          "TVI910 cursor addressing used");
    check(buffer_contains(g_ansi, written, "\x1bT", 2),
          "TVI910 erase-to-end-of-line used");
    check(!buffer_has_csi(g_ansi, written), "no ANSI CSI in TVI910 output");

    /* Without reverse video the selected row gets an explicit marker. */
    term_profile_t no_reverse = *tv;
    no_reverse.has_reverse = false;
    menu_set_profile(&g_menu, &no_reverse);
    menu_render(&g_menu, &g_screen);
    check(g_screen.text[2][0] == '>', "selected row marker without reverse");

    menu_set_profile(&g_menu, tv);
    check(term_profile_key_special(tv, 0x0B) == TERM_KEY_UP, "TVI910 ^K = up");
    check(term_profile_key_special(tv, 0x0A) == TERM_KEY_DOWN, "TVI910 ^J = down");
    check(term_profile_key_special(tv, 0x16) == TERM_KEY_DOWN,
          "TVI910 ^V = down");
    check(term_profile_key_special(tv, 0x0C) == TERM_KEY_RIGHT,
          "TVI910 ^L = right");
    check(term_profile_key_special(tv, 0x08) == TERM_KEY_LEFT,
          "TVI910 ^H = left");
    check(term_profile_key_special(tv, 0x7F) == TERM_KEY_BACKSPACE,
          "TVI910 RUB OUT = backspace");
    check(term_profile_key_special(tv, 0x12) == TERM_KEY_REDRAW,
          "TVI910 ^R = repaint");

    menu_set_profile(&g_menu, term_profile_get(TERM_PROFILE_VT100));
    end_group("P10-profile", before);
}

int menu_test_run(void)
{
    s_checks = 0;
    s_failures = 0;

    printf("[menu-test] starting\n");

    test_main_screen();
    test_navigation();
    test_password_mask();
    test_validation();
    test_save_and_discard();
    test_timeout();
    test_ascii_and_ansi();
    test_wide_screen();
    test_toggles_and_enums();
    test_partial_refresh();
    test_logs_and_counters();
    test_tv910_profile();

    printf("[menu-test] %d checks, %d failure(s): %s\n", s_checks, s_failures,
           s_failures == 0 ? "ALL PASS" : "FAILED");
    return s_failures;
}