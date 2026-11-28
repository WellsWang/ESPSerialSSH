#include "menu.h"

#include <stdio.h>
#include <string.h>

/* -------------------------------------------------------------------------- */
/* Screen helpers                                                             */
/* -------------------------------------------------------------------------- */

static int clamp_cols(int cols)
{
    if (cols < 40) {
        return 40;
    }
    if (cols > MENU_COLS_MAX) {
        return MENU_COLS_MAX;
    }
    return cols;
}

void menu_screen_clear(menu_screen_t *screen, int cols)
{
    memset(screen, 0, sizeof(*screen));
    screen->cols = clamp_cols(cols);
}

void menu_screen_puts(menu_screen_t *screen, int row, int col, const char *text)
{
    if (row < 0 || row >= MENU_ROWS || text == NULL) {
        return;
    }
    for (int i = 0; text[i] != '\0' && (col + i) < screen->cols; i++) {
        if (col + i < 0) {
            continue;
        }
        char c = text[i];
        if ((unsigned char)c < 0x20 || (unsigned char)c > 0x7E) {
            c = '?'; /* the menu is ASCII-only by design */
        }
        screen->text[row][col + i] = c;
    }
}

void menu_screen_fill(menu_screen_t *screen, int row, int col, int count,
                      char ch, bool inverse)
{
    if (row < 0 || row >= MENU_ROWS) {
        return;
    }
    for (int i = 0; i < count; i++) {
        int c = col + i;
        if (c < 0 || c >= screen->cols) {
            continue;
        }
        screen->text[row][c] = ch;
        screen->inverse[row][c] = inverse ? 1 : 0;
    }
}

static const term_profile_t *active_profile(const menu_t *menu)
{
    return menu->profile != NULL ? menu->profile
                                 : term_profile_get(TERM_PROFILE_VT100);
}

static bool emit_row(const term_profile_t *profile,
                     const menu_screen_t *screen, int row, char *out,
                     size_t out_size, size_t *written)
{
    size_t pos = 0;
    if (profile == NULL) {
        profile = term_profile_get(TERM_PROFILE_VT100);
    }

    int last = screen->cols - 1;
    while (last >= 0 &&
           (screen->text[row][last] == ' ' || screen->text[row][last] == '\0')) {
        last--;
    }
    if (profile->avoid_last_col && last >= screen->cols - 1) {
        /* Writing the last cell can trigger auto-wrap on some terminals. */
        last = screen->cols - 2;
    }

    size_t n = term_profile_cup(profile, out, out_size, row, 0);
    if (n == 0) {
        return false;
    }
    pos += n;

    bool inverse = false;
    for (int col = 0; col <= last; col++) {
        bool want = profile->has_reverse && screen->inverse[row][col] != 0;
        if (want != inverse) {
            n = term_profile_reverse(profile, out + pos, out_size - pos, want);
            if (n == 0) {
                return false;
            }
            pos += n;
            inverse = want;
        }
        if (pos >= out_size) {
            return false;
        }
        char c = screen->text[row][col];
        out[pos++] = c != '\0' ? c : ' ';
    }
    if (inverse) {
        n = term_profile_reverse(profile, out + pos, out_size - pos, false);
        if (n == 0) {
            return false;
        }
        pos += n;
    }

    if (profile->has_el) {
        n = term_profile_el(profile, out + pos, out_size - pos);
        if (n == 0) {
            return false;
        }
        pos += n;
    } else {
        /* No erase-to-end-of-line: pad the rest of the row with spaces. */
        int pad_to = screen->cols - (profile->avoid_last_col ? 1 : 0);
        for (int col = last + 1; col < pad_to; col++) {
            if (pos >= out_size) {
                return false;
            }
            out[pos++] = ' ';
        }
    }

    if (written != NULL) {
        *written = pos;
    }
    return true;
}

bool menu_screen_to_stream(const term_profile_t *profile,
                           const menu_screen_t *screen, char *out,
                           size_t out_size, size_t *written)
{
    if (screen == NULL || out == NULL || out_size == 0) {
        return false;
    }

    size_t pos = term_profile_clear(profile, out, out_size);
    if (pos == 0) {
        return false;
    }

    for (int row = 0; row < MENU_ROWS; row++) {
        size_t row_bytes = 0;
        if (!emit_row(profile, screen, row, out + pos, out_size - pos,
                      &row_bytes)) {
            return false;
        }
        pos += row_bytes;
    }

    if (written != NULL) {
        *written = pos;
    }
    return true;
}

bool menu_screen_to_ansi(const menu_screen_t *screen, char *out, size_t out_size,
                         size_t *written)
{
    return menu_screen_to_stream(term_profile_get(TERM_PROFILE_VT100), screen,
                                 out, out_size, written);
}

/* -------------------------------------------------------------------------- */
/* Page definitions                                                           */
/* -------------------------------------------------------------------------- */

#define ITEM_TEXT(lbl, field, cap)                                            \
    { lbl, MENU_ITEM_TEXT, offsetof(app_config_t, field), cap, NULL, NULL, 0, 0, 0, \
      MENU_ACTION_NONE }
#define ITEM_PASS(lbl, field, cap)                                            \
    { lbl, MENU_ITEM_PASSWORD, offsetof(app_config_t, field), cap, NULL, NULL, 0, \
      0, 0, MENU_ACTION_NONE }
#define ITEM_BOOL(lbl, field)                                                 \
    { lbl, MENU_ITEM_BOOL, offsetof(app_config_t, field), 1, NULL, NULL, 0, 0, 0, \
      MENU_ACTION_NONE }
#define ITEM_UINT(lbl, field, width, lo, hi)                                  \
    { lbl, MENU_ITEM_UINT, offsetof(app_config_t, field), width, NULL, NULL, 0, lo, \
      hi, MENU_ACTION_NONE }
#define ITEM_ENUM(lbl, field, width, names, vals, count)                       \
    { lbl, MENU_ITEM_ENUM, offsetof(app_config_t, field), width, names, vals, count, \
      0, 0, MENU_ACTION_NONE }
#define ITEM_INFO(lbl, id)                                                    \
    { lbl, MENU_ITEM_INFO, id, 0, NULL, NULL, 0, 0, 0, MENU_ACTION_NONE }
#define ITEM_PAGE(lbl, idx)                                                   \
    { lbl, MENU_ITEM_PAGE, idx, 0, NULL, NULL, 0, 0, 0, MENU_ACTION_NONE }
#define ITEM_ACTION(lbl, act)                                                 \
    { lbl, MENU_ITEM_ACTION, 0, 0, NULL, NULL, 0, 0, 0, act }

static const char *const parity_names[] = { "none", "even", "odd" };
static const char *const baud_names[] = { "9600", "19200", "38400", "57600", "115200" };
static const uint32_t baud_values[] = { 9600, 19200, 38400, 57600, 115200 };
static const char *const databits_names[] = { "7", "8" };
static const uint32_t databits_values[] = { 7, 8 };
static const char *const stopbits_names[] = { "1", "2" };
static const uint32_t stopbits_values[] = { 1, 2 };
static const char *const columns_names[] = { "80", "132" };
static const uint32_t columns_values[] = { 80, 132 };
static const char *const newline_names[] = { "raw", "lf_to_crlf", "auto" };
static const char *const backspace_names[] = { "raw", "del_to_bs", "bs_to_del" };
static const char *const utf8_names[] = { "replace", "drop", "raw" };
static const char *const hostkey_names[] = { "strict", "tofu", "off" };
static const char *const loglevel_names[] = { "error", "warn", "info", "debug" };

static const menu_item_t network_items[] = {
    ITEM_TEXT("SSID", wifi.ssid, CFG_SSID_LEN),
    ITEM_PASS("Password", wifi.password, CFG_WIFI_PASS_LEN),
    ITEM_BOOL("DHCP", wifi.dhcp),
    ITEM_TEXT("IP address", wifi.ip, CFG_IP_LEN),
    ITEM_TEXT("Netmask", wifi.netmask, CFG_IP_LEN),
    ITEM_TEXT("Gateway", wifi.gateway, CFG_IP_LEN),
    ITEM_TEXT("DNS", wifi.dns, CFG_IP_LEN),
    ITEM_TEXT("Hostname", wifi.hostname, CFG_HOSTNAME_LEN),
    ITEM_BOOL("Auto reconnect", wifi.auto_reconnect),
    ITEM_BOOL("Power save", wifi.power_save),
    ITEM_ACTION("Scan networks", MENU_ACTION_SCAN),
};

static const menu_item_t ssh_items[] = {
    ITEM_TEXT("Host", ssh.host, CFG_SSH_HOST_LEN),
    ITEM_UINT("Port", ssh.port, 2, 1, 65535),
    ITEM_TEXT("Username", ssh.username, CFG_SSH_USER_LEN),
    ITEM_PASS("Password", ssh.password, CFG_SSH_PASS_LEN),
    ITEM_BOOL("Auto connect", ssh.auto_connect),
    ITEM_UINT("Keepalive (s)", ssh.keepalive_sec, 2, 0, 300),
    ITEM_UINT("Timeout (s)", ssh.connect_timeout_sec, 2, 5, 60),
    ITEM_ENUM("Host key", ssh.host_key_policy, 1, hostkey_names, NULL, 3),
    ITEM_INFO("Fingerprint", MENU_INFO_HOSTKEY),
    ITEM_ACTION("Forget host key", MENU_ACTION_FORGET_HOSTKEY),
    ITEM_ACTION("Test connection", MENU_ACTION_SSH_TEST),
};

static const menu_item_t serial_items[] = {
    ITEM_ENUM("Baud rate", serial.baud, 4, baud_names, baud_values, 5),
    ITEM_ENUM("Data bits", serial.data_bits, 1, databits_names, databits_values, 2),
    ITEM_ENUM("Parity", serial.parity, 1, parity_names, NULL, 3),
    ITEM_ENUM("Stop bits", serial.stop_bits, 1, stopbits_names, stopbits_values, 2),
    ITEM_ENUM("Columns", serial.columns, 2, columns_names, columns_values, 2),
    ITEM_ENUM("Newline", serial.newline_mode, 1, newline_names, NULL, 3),
    ITEM_ENUM("Backspace", serial.backspace_mode, 1, backspace_names, NULL, 3),
    ITEM_ENUM("UTF-8 fallback", serial.utf8_fallback, 1, utf8_names, NULL, 3),
};

static const menu_item_t system_items[] = {
    ITEM_TEXT("Device name", system.device_name, CFG_DEVICE_NAME_LEN),
    ITEM_UINT("Menu timeout (s)", system.menu_timeout_sec, 2, 60, 3600),
    ITEM_ENUM("Log level", system.log_level, 1, loglevel_names, NULL, 4),
    ITEM_BOOL("Status LED", system.led_enabled),
    ITEM_ACTION("Factory reset", MENU_ACTION_FACTORY_RESET),
    ITEM_ACTION("Reboot", MENU_ACTION_REBOOT),
};

static const menu_item_t diagnostics_items[] = {
    ITEM_INFO("Firmware", MENU_INFO_VERSION),
    ITEM_INFO("Uptime", MENU_INFO_UPTIME),
    ITEM_INFO("Free heap", MENU_INFO_HEAP),
    ITEM_INFO("Min heap", MENU_INFO_MIN_HEAP),
    ITEM_INFO("PSRAM free", MENU_INFO_PSRAM),
    ITEM_INFO("Wi-Fi", MENU_INFO_WIFI),
    ITEM_INFO("Wi-Fi IP", MENU_INFO_WIFI_IP),
    ITEM_INFO("Wi-Fi RSSI", MENU_INFO_WIFI_RSSI),
    ITEM_INFO("Wi-Fi reconnects", MENU_INFO_RECONNECTS),
    ITEM_INFO("SSH session", MENU_INFO_SSH),
    ITEM_INFO("UART1 errors", MENU_INFO_UART_ERRORS),
    ITEM_INFO("VT100 filter", MENU_INFO_VT100),
    ITEM_INFO("UART1 bytes", MENU_INFO_UART),
    ITEM_INFO("UART1 overflow", MENU_INFO_OVF),
    ITEM_INFO("Config slot", MENU_INFO_SLOT),
    ITEM_INFO("Terminal mode", MENU_INFO_TERM),
};

static const menu_page_t pages[] = {
    { "Network", network_items, (int)(sizeof(network_items) / sizeof(network_items[0])) },
    { "SSH", ssh_items, (int)(sizeof(ssh_items) / sizeof(ssh_items[0])) },
    { "Serial / Terminal", serial_items, (int)(sizeof(serial_items) / sizeof(serial_items[0])) },
    { "System", system_items, (int)(sizeof(system_items) / sizeof(system_items[0])) },
    { "Diagnostics", diagnostics_items, (int)(sizeof(diagnostics_items) / sizeof(diagnostics_items[0])) },
};

#define PAGE_COUNT ((int)(sizeof(pages) / sizeof(pages[0])))

static const menu_item_t main_items[] = {
    ITEM_PAGE("Network", 0),
    ITEM_PAGE("SSH", 1),
    ITEM_PAGE("Serial / Terminal", 2),
    ITEM_PAGE("System", 3),
    ITEM_PAGE("Diagnostics", 4),
    ITEM_ACTION("Logs", MENU_ACTION_LOGS),
    ITEM_ACTION("Connect now", MENU_ACTION_CONNECT),
    ITEM_ACTION("Save & exit", MENU_ACTION_SAVE_EXIT),
    ITEM_ACTION("Discard & exit", MENU_ACTION_DISCARD_EXIT),
};

#define MAIN_COUNT ((int)(sizeof(main_items) / sizeof(main_items[0])))

/* -------------------------------------------------------------------------- */
/* Item access                                                                */
/* -------------------------------------------------------------------------- */

static int item_count(const menu_t *menu)
{
    return menu->page < 0 ? MAIN_COUNT : pages[menu->page].item_count;
}

static const menu_item_t *item_at(const menu_t *menu, int index)
{
    if (index < 0 || index >= item_count(menu)) {
        return NULL;
    }
    return menu->page < 0 ? &main_items[index] : &pages[menu->page].items[index];
}

static const menu_item_t *current_item(const menu_t *menu)
{
    return item_at(menu, menu->selected);
}

static int display_number(const menu_t *menu, int index)
{
    if (menu->page < 0 && index == MAIN_COUNT - 1) {
        return 0; /* "0" is reserved for Discard & exit on the main page */
    }
    return index + 1;
}

static bool is_serial_field(const menu_item_t *item)
{
    size_t first = offsetof(app_config_t, serial);
    size_t last = first + sizeof(cfg_serial_t);
    return item->offset >= first && item->offset < last;
}

static uint32_t enum_value(const menu_item_t *item, int index)
{
    return item->values != NULL ? item->values[index] : (uint32_t)index;
}

static uint32_t item_read_num(const menu_t *menu, const menu_item_t *item)
{
    const uint8_t *base = (const uint8_t *)&menu->draft + item->offset;
    switch (item->size) {
    case 1:
        return *base;
    case 4: {
        uint32_t value;
        memcpy(&value, base, sizeof(value));
        return value;
    }
    default: {
        uint16_t value;
        memcpy(&value, base, sizeof(value));
        return value;
    }
    }
}

static void item_write_num(menu_t *menu, const menu_item_t *item, uint32_t value)
{
    uint8_t *base = (uint8_t *)&menu->draft + item->offset;
    switch (item->size) {
    case 1: {
        *base = (uint8_t)value;
        break;
    }
    case 4:
        memcpy(base, &value, sizeof(value));
        break;
    default: {
        uint16_t narrow = (uint16_t)value;
        memcpy(base, &narrow, sizeof(narrow));
        break;
    }
    }
}

static const char *item_text(const menu_t *menu, const menu_item_t *item)
{
    return (const char *)&menu->draft + item->offset;
}

static void item_write_text(menu_t *menu, const menu_item_t *item, const char *text)
{
    char *dst = (char *)&menu->draft + item->offset;
    size_t cap = item->size > 0 ? item->size : 1;
    size_t len = strlen(text);
    if (len > cap - 1) {
        len = cap - 1;
    }
    memcpy(dst, text, len);
    dst[len] = '\0';
}

/* -------------------------------------------------------------------------- */
/* Value formatting                                                           */
/* -------------------------------------------------------------------------- */

static void format_info(const menu_t *menu, int which, char *out, size_t cap)
{
    const menu_diag_t *d = &menu->diag;
    switch (which) {
    case MENU_INFO_UPTIME:
        snprintf(out, cap, "%uh %02um %02us", (unsigned)(d->uptime_s / 3600),
                 (unsigned)((d->uptime_s / 60) % 60), (unsigned)(d->uptime_s % 60));
        break;
    case MENU_INFO_HEAP:
        snprintf(out, cap, "%u KB", (unsigned)(d->free_heap / 1024));
        break;
    case MENU_INFO_MIN_HEAP:
        snprintf(out, cap, "%u KB", (unsigned)(d->min_heap / 1024));
        break;
    case MENU_INFO_PSRAM:
        snprintf(out, cap, "%u KB", (unsigned)(d->psram_free / 1024));
        break;
    case MENU_INFO_UART:
        snprintf(out, cap, "rx %u / tx %u", (unsigned)d->rx_bytes,
                 (unsigned)d->tx_bytes);
        break;
    case MENU_INFO_OVF:
        snprintf(out, cap, "%u", (unsigned)d->rx_overflow);
        break;
    case MENU_INFO_SLOT:
        if (d->slot == '-') {
            snprintf(out, cap, "- (defaults)");
        } else {
            snprintf(out, cap, "%c (%s)", d->slot,
                     d->configured ? "configured" : "incomplete");
        }
        break;
    case MENU_INFO_VERSION:
        snprintf(out, cap, "%s", d->version[0] ? d->version : "-");
        break;
    case MENU_INFO_WIFI: {
        const menu_wifi_info_t *w = &menu->wifi;
        if (w->error[0] != '\0') {
            snprintf(out, cap, "%s (%s)", w->state[0] ? w->state : "-", w->error);
        } else {
            snprintf(out, cap, "%s", w->state[0] ? w->state : "-");
        }
        break;
    }
    case MENU_INFO_WIFI_IP:
        snprintf(out, cap, "%s", menu->wifi.ip[0] ? menu->wifi.ip : "-");
        break;
    case MENU_INFO_WIFI_RSSI: {
        int bars = wifi_rssi_bars(menu->wifi.rssi);
        char meter[9];
        int i;
        for (i = 0; i < 4; i++) {
            meter[i] = i < bars ? '#' : '.';
        }
        meter[4] = '\0';
        snprintf(out, cap, "%d dBm [%s]", menu->wifi.rssi, meter);
        break;
    }
    case MENU_INFO_RECONNECTS:
        snprintf(out, cap, "%u", (unsigned)menu->wifi.reconnects);
        break;
    case MENU_INFO_SSH:
        snprintf(out, cap, "%s  rx %u / tx %u", menu->ssh.state,
                 (unsigned)menu->ssh.rx_bytes, (unsigned)menu->ssh.tx_bytes);
        break;
    case MENU_INFO_HOSTKEY:
        snprintf(out, cap, "%s", menu->hostkey[0] ? menu->hostkey : "(not stored)");
        break;
    case MENU_INFO_UART_ERRORS:
        snprintf(out, cap, "ovf %u frame %u parity %u",
                 (unsigned)menu->uart_overflow, (unsigned)menu->uart_frame,
                 (unsigned)menu->uart_parity);
        break;
    case MENU_INFO_VT100:
        snprintf(out, cap, "utf8 replaced %u, seq dropped %u",
                 (unsigned)menu->vt_utf8, (unsigned)menu->vt_sequences);
        break;
    case MENU_INFO_TERM:
        snprintf(out, cap, "%s", menu->diag.term[0] ? menu->diag.term : "-");
        break;
    default:
        out[0] = '\0';
        break;
    }
}

static void format_value(const menu_t *menu, const menu_item_t *item, char *out,
                         size_t cap)
{
    switch (item->type) {
    case MENU_ITEM_TEXT:
        snprintf(out, cap, "%s", item_text(menu, item));
        break;
    case MENU_ITEM_PASSWORD:
        snprintf(out, cap, "%s", item_text(menu, item)[0] ? "********" : "");
        break;
    case MENU_ITEM_UINT:
        snprintf(out, cap, "%u", (unsigned)item_read_num(menu, item));
        break;
    case MENU_ITEM_BOOL:
        snprintf(out, cap, "%s", item_read_num(menu, item) ? "On" : "Off");
        break;
    case MENU_ITEM_ENUM: {
        uint32_t value = item_read_num(menu, item);
        const char *name = "?";
        for (int i = 0; i < item->name_count; i++) {
            if (enum_value(item, i) == value) {
                name = item->names[i];
                break;
            }
        }
        snprintf(out, cap, "%s", name);
        break;
    }
    case MENU_ITEM_INFO:
        format_info(menu, (int)item->offset, out, cap);
        break;
    default:
        out[0] = '\0';
        break;
    }
}

/* -------------------------------------------------------------------------- */
/* Rendering                                                                  */
/* -------------------------------------------------------------------------- */

static void put_banner(menu_screen_t *screen, const char *left, const char *right)
{
    menu_screen_fill(screen, 0, 0, screen->cols, ' ', true);

    char line[MENU_COLS_MAX + 1];
    snprintf(line, sizeof(line), " %s", left);
    menu_screen_puts(screen, 0, 0, line);
    for (int i = 0; line[i] && i < screen->cols; i++) {
        screen->inverse[0][i] = 1;
    }

    if (right != NULL && right[0] != '\0') {
        int len = (int)strlen(right);
        int col = screen->cols - len - 1;
        if (col > 2) {
            menu_screen_puts(screen, 0, col, right);
            for (int i = col; i < col + len && i < screen->cols; i++) {
                screen->inverse[0][i] = 1;
            }
        }
    }
}

static void put_separator(menu_screen_t *screen, int row)
{
    /* A short rule: the terminal drops bytes in long bursts, so every byte
     * counts. A few dashes read as a separator just as well as 79 of them. */
    menu_screen_fill(screen, row, 0, 20, '-', false);
}

static void render_confirm(menu_t *menu, menu_screen_t *screen)
{
    const char *question = "Save the configuration?";
    const char *detail = "";
    switch (menu->confirm_action) {
    case MENU_ACTION_DISCARD_EXIT:
        question = "Discard unsaved changes and exit?";
        break;
    case MENU_ACTION_FACTORY_RESET:
        question = "Factory reset: erase config and host keys?";
        detail = "This cannot be undone.";
        break;
    default:
        break;
    }

    int width = screen->cols - 8;
    if (width > 60) {
        width = 60;
    }
    int height = 7;
    int top = (MENU_ROWS - height) / 2;
    int left = (screen->cols - width) / 2;

    for (int row = 0; row < height; row++) {
        menu_screen_fill(screen, top + row, 0, screen->cols, ' ', false);
    }
    for (int col = 0; col < width; col++) {
        screen->text[top][left + col] = '-';
        screen->text[top + height - 1][left + col] = '-';
    }
    for (int row = 0; row < height; row++) {
        screen->text[top + row][left] = '|';
        screen->text[top + row][left + width - 1] = '|';
    }
    screen->text[top][left] = '+';
    screen->text[top][left + width - 1] = '+';
    screen->text[top + height - 1][left] = '+';
    screen->text[top + height - 1][left + width - 1] = '+';

    menu_screen_puts(screen, top + 1, left + 2, question);
    if (detail[0] != '\0') {
        menu_screen_puts(screen, top + 2, left + 2, detail);
    }
    menu_screen_puts(screen, top + 4, left + 4, "Y = confirm    N / Esc = cancel");
}

static void render_item_row(const menu_t *menu, menu_screen_t *screen, int index,
                            int label_col, int colon_col, int value_col)
{
    const menu_item_t *item = item_at(menu, index);
    if (item == NULL) {
        return;
    }
    int row = 2 + index;
    if (row > MENU_ROWS - 4) {
        return;
    }

    char line[MENU_COLS_MAX + 1];
    bool selected = (index == menu->selected);

    menu_screen_fill(screen, row, 0, screen->cols, ' ', selected);
    if (selected && !active_profile(menu)->has_reverse) {
        /* No inverse-video attribute: mark the selected row explicitly. */
        screen->text[row][0] = '>';
    }

    snprintf(line, sizeof(line), "%2d)", display_number(menu, index));
    menu_screen_puts(screen, row, 2, line);

    char label[40];
    snprintf(label, sizeof(label), "%s", item->label);
    menu_screen_puts(screen, row, label_col, label);
    if (colon_col < screen->cols) {
        screen->text[row][colon_col] = ':';
    }

    char value[MENU_COLS_MAX + 1];
    if (selected && menu->state == MENU_STATE_EDIT && index == menu->edit_field) {
        if (item->type == MENU_ITEM_PASSWORD) {
            /* Never echo secret characters, not even while typing. */
            char stars[sizeof(menu->edit_buf)];
            size_t count = menu->edit_len < sizeof(stars) - 1
                               ? menu->edit_len
                               : sizeof(stars) - 1;
            memset(stars, '*', count);
            stars[count] = '\0';
            snprintf(value, sizeof(value), "%.*s_", (int)(sizeof(value) - 2), stars);
        } else {
            snprintf(value, sizeof(value), "%.*s_", (int)(sizeof(value) - 2),
                     menu->edit_buf);
        }
    } else {
        format_value(menu, item, value, sizeof(value));
    }
    menu_screen_puts(screen, row, value_col, value);
}

static bool screen_rows_equal(const menu_screen_t *a, const menu_screen_t *b,
                              int row)
{
    for (int col = 0; col < b->cols; col++) {
        char ca = (col < a->cols) ? a->text[row][col] : 0;
        if (ca != b->text[row][col]) {
            return false;
        }
        if (a->inverse[row][col] != b->inverse[row][col]) {
            return false;
        }
    }
    return true;
}

bool menu_screen_diff_ex(const term_profile_t *profile,
                         const menu_screen_t *previous,
                         const menu_screen_t *current, char *out,
                         size_t out_size, size_t *written, int *rows_changed)
{
    if (current == NULL || out == NULL || out_size == 0) {
        return false;
    }

    if (profile == NULL) {
        profile = term_profile_get(TERM_PROFILE_VT100);
    }

    size_t pos = 0;
    int count = 0;
    bool full = (previous == NULL) || (previous->cols != current->cols);

    if (full) {
        pos = term_profile_clear(profile, out, out_size);
        if (pos == 0) {
            return false;
        }
    }

    for (int row = 0; row < MENU_ROWS; row++) {
        if (!full && screen_rows_equal(previous, current, row)) {
            continue;
        }
        size_t n = 0;
        if (!emit_row(profile, current, row, out + pos, out_size - pos, &n)) {
            return false;
        }
        pos += n;
        count++;
    }

    if (written != NULL) {
        *written = pos;
    }
    if (rows_changed != NULL) {
        *rows_changed = count;
    }
    return true;
}

bool menu_screen_diff(const menu_screen_t *previous, const menu_screen_t *current,
                      char *out, size_t out_size, size_t *written,
                      int *rows_changed)
{
    return menu_screen_diff_ex(term_profile_get(TERM_PROFILE_VT100), previous,
                               current, out, out_size, written, rows_changed);
}

static void render_scan_list(const menu_t *menu, menu_screen_t *screen)
{
    int row = 2;

    if (menu->scan.scanning) {
        menu_screen_puts(screen, row, 2, "Scanning... please wait");
        return;
    }
    if (menu->scan.count == 0) {
        menu_screen_puts(screen, row, 2, "No networks found. Press R to scan again.");
        return;
    }

    for (int i = 0; i < menu->scan.count && row < MENU_ROWS - 4; i++, row++) {
        const wifi_scan_entry_t *entry = &menu->scan.entries[i];
        bool current = strcmp(entry->ssid, menu->draft.wifi.ssid) == 0;

        menu_screen_fill(screen, row, 0, screen->cols, ' ', i == menu->scan.selected);

        char line[96];
        snprintf(line, sizeof(line), "%2d) %-24.24s %4d dBm  %-9s%s", i + 1,
                 entry->ssid, entry->rssi, wifi_auth_name(entry->authmode),
                 current ? " *" : "");
        menu_screen_puts(screen, row, 2, line);
    }
}

static void render_log_list(const menu_t *menu, menu_screen_t *screen)
{
    if (menu->log_count <= 0) {
        menu_screen_puts(screen, 2, 2, "No log lines yet");
        return;
    }

    for (int i = 0; i < menu->log_count && i < MENU_LOG_LINES; i++) {
        menu_screen_puts(screen, 2 + i, 1, menu->log_lines[i]);
    }
}

void menu_render(const menu_t *menu, menu_screen_t *screen)
{
    char line[MENU_COLS_MAX + 1];
    const term_profile_t *profile = active_profile(menu);

    int cols = (int)menu->draft.serial.columns;
    if (profile->native) {
        cols = profile->cols;
    }
    menu_screen_clear(screen, cols);

    const char *title;
    if (menu->state == MENU_STATE_SCAN) {
        title = "Scan networks";
    } else if (menu->state == MENU_STATE_LOGS) {
        title = "Logs (newest first)";
    } else {
        title = menu->page < 0 ? "Main menu" : pages[menu->page].title;
    }
    snprintf(line, sizeof(line), "ESPSerialSSH [%s] | %s", profile->short_name,
             title);
    put_banner(screen, line, menu_has_unsaved(menu) ? "modified" : NULL);
    put_separator(screen, 1);

    int colon_col = screen->cols >= 120 ? 34 : 26;
    if (menu->state == MENU_STATE_SCAN) {
        render_scan_list(menu, screen);
    } else if (menu->state == MENU_STATE_LOGS) {
        render_log_list(menu, screen);
    } else {
        int count = item_count(menu);
        for (int i = 0; i < count; i++) {
            render_item_row(menu, screen, i, 6, colon_col, colon_col + 2);
        }
    }

    /* Status line: the last error or hint. */
    put_separator(screen, MENU_ROWS - 3);
    if (menu->status[0] != '\0') {
        menu_screen_puts(screen, MENU_ROWS - 2, 1, menu->status);
    } else if (menu->state == MENU_STATE_SCAN) {
        menu_screen_puts(screen, MENU_ROWS - 2, 1,
                         "Enter = use this SSID   R = rescan   Esc = cancel");
    } else if (menu->state == MENU_STATE_LOGS) {
        menu_screen_puts(screen, MENU_ROWS - 2, 1,
                         "Up = older   Down = newer   C = clear   Esc = back");
    } else if (profile->native) {
        menu_screen_puts(screen, MENU_ROWS - 2, 1,
                         "Enter = select   Esc = back   Up/Down = move   Right = change");
    } else {
        menu_screen_puts(screen, MENU_ROWS - 2, 1,
                         "Enter = select   Esc = back   Up/Down = move   Left/Right = change");
    }
    snprintf(line, sizeof(line), "Menu: %dx24 ASCII | %s | P10 | %s repaint",
             screen->cols, profile->short_name,
             profile->native ? "Ctrl+R" : "Ctrl+L");
    menu_screen_puts(screen, MENU_ROWS - 1, 1, line);

    if (menu->state == MENU_STATE_CONFIRM) {
        render_confirm((menu_t *)menu, screen);
    }
}

/* -------------------------------------------------------------------------- */
/* State machine                                                              */
/* -------------------------------------------------------------------------- */

bool menu_has_unsaved(const menu_t *menu)
{
    return memcmp(&menu->draft, &menu->saved, sizeof(menu->draft)) != 0;
}

bool menu_wants_exit(const menu_t *menu)
{
    return menu->exit_requested;
}

void menu_init(menu_t *menu, const app_config_t *cfg, uint32_t now_ms)
{    memset(menu, 0, sizeof(*menu));
    menu->draft = *cfg;
    menu->saved = *cfg;
    menu->profile = term_profile_get(TERM_PROFILE_VT100);
    menu->state = MENU_STATE_MAIN;
    menu->page = -1;
    menu->selected = 0;
    menu->last_activity_ms = now_ms;
    menu->timeout_ms = (uint32_t)cfg->system.menu_timeout_sec * 1000u;
    snprintf(menu->diag.version, sizeof(menu->diag.version), "P10");
    menu->diag.slot = '-';

    menu->scan.count = 0;
    menu->scan.selected = 0;
    menu->scan.scanning = false;
    menu->scan_request = false;
    menu->wifi.state[0] = '\0';
    menu->wifi.ip[0] = '\0';
    menu->wifi.gateway[0] = '\0';
    menu->wifi.rssi = 0;
    menu->wifi.reconnects = 0;
    menu->wifi.error[0] = '\0';
}

void menu_set_profile(menu_t *menu, const term_profile_t *profile)
{
    menu->profile = profile != NULL ? profile
                                    : term_profile_get(TERM_PROFILE_VT100);
}

static void set_status(menu_t *menu, const char *text)
{
    snprintf(menu->status, sizeof(menu->status), "%s", text);
}

static void clear_status(menu_t *menu)
{
    menu->status[0] = '\0';
}

static void backup_field(menu_t *menu, const menu_item_t *item)
{
    if (item->type == MENU_ITEM_TEXT || item->type == MENU_ITEM_PASSWORD) {
        snprintf(menu->edit_backup, sizeof(menu->edit_backup), "%s",
                 item_text(menu, item));
    } else {
        menu->edit_backup_num = item_read_num(menu, item);
    }
}

static void restore_field(menu_t *menu, const menu_item_t *item)
{
    if (item->type == MENU_ITEM_TEXT || item->type == MENU_ITEM_PASSWORD) {
        item_write_text(menu, item, menu->edit_backup);
    } else {
        item_write_num(menu, item, menu->edit_backup_num);
    }
}

/* Returns true when the draft is still valid; restores the field otherwise. */
static bool validate_field(menu_t *menu, const menu_item_t *item)
{
    char reason[96];
    cfg_err_t err = config_validate(&menu->draft, reason, sizeof(reason));
    if (err != CFG_OK) {
        restore_field(menu, item);
        snprintf(menu->status, sizeof(menu->status), "Error: %s", reason);
        return false;
    }

    if (is_serial_field(item)) {
        set_status(menu, "Serial change: reboot to apply");
    } else {
        clear_status(menu);
    }
    return true;
}

static void begin_edit(menu_t *menu, const menu_item_t *item, int index)
{
    backup_field(menu, item);
    menu->edit_field = index;
    menu->edit_len = 0;

    char value[sizeof(menu->edit_buf)];
    if (item->type == MENU_ITEM_UINT) {
        snprintf(value, sizeof(value), "%u", (unsigned)item_read_num(menu, item));
    } else {
        snprintf(value, sizeof(value), "%s", item_text(menu, item));
    }
    menu->edit_len = strlen(value);
    if (menu->edit_len >= sizeof(menu->edit_buf)) {
        menu->edit_len = sizeof(menu->edit_buf) - 1;
    }
    memcpy(menu->edit_buf, value, menu->edit_len);
    menu->edit_buf[menu->edit_len] = '\0';

    menu->state = MENU_STATE_EDIT;
    clear_status(menu);
}

static bool commit_edit(menu_t *menu)
{
    const menu_item_t *item = item_at(menu, menu->edit_field);
    if (item == NULL) {
        menu->state = MENU_STATE_PAGE;
        return true;
    }

    if (item->type == MENU_ITEM_UINT) {
        if (menu->edit_len == 0) {
            set_status(menu, "Error: enter a number");
            return true;
        }
        uint32_t value = 0;
        for (size_t i = 0; i < menu->edit_len; i++) {
            if (menu->edit_buf[i] < '0' || menu->edit_buf[i] > '9') {
                set_status(menu, "Error: digits only");
                return true;
            }
            value = value * 10 + (uint32_t)(menu->edit_buf[i] - '0');
            if (value > item->max) {
                break;
            }
        }
        if (value < item->min || value > item->max) {
            snprintf(menu->status, sizeof(menu->status),
                     "Error: %s must be %u-%u", item->label,
                     (unsigned)item->min, (unsigned)item->max);
            return true;
        }
        item_write_num(menu, item, value);
    } else {
        item_write_text(menu, item, menu->edit_buf);
    }

    if (!validate_field(menu, item)) {
        return true; /* stay in edit mode so the user can correct it */
    }
    menu->state = menu->page < 0 ? MENU_STATE_MAIN : MENU_STATE_PAGE;
    return true;
}

static bool activate_item(menu_t *menu, uint32_t now_ms);

static bool handle_edit_key(menu_t *menu, int key)
{
    const menu_item_t *item = item_at(menu, menu->edit_field);

    if (key == MENU_KEY_ESC) {
        if (item != NULL) {
            restore_field(menu, item);
        }
        menu->state = menu->page < 0 ? MENU_STATE_MAIN : MENU_STATE_PAGE;
        clear_status(menu);
        return true;
    }
    if (key == MENU_KEY_ENTER) {
        return commit_edit(menu);
    }
    if (key == MENU_KEY_BACKSPACE) {
        if (menu->edit_len > 0) {
            menu->edit_buf[--menu->edit_len] = '\0';
        }
        return true;
    }
    if (key < 0x100 && key >= 0x20 && key <= 0x7E) {
        bool numeric = item != NULL && item->type == MENU_ITEM_UINT;
        if (numeric && (key < '0' || key > '9')) {
            return false;
        }
        size_t max_len = sizeof(menu->edit_buf) - 1;
        if (item != NULL && item->type != MENU_ITEM_UINT && item->size > 0) {
            max_len = item->size - 1;
        }
        if (menu->edit_len < max_len) {
            menu->edit_buf[menu->edit_len++] = (char)key;
            menu->edit_buf[menu->edit_len] = '\0';
        }
        return true;
    }
    return false;
}

static void backup_field(menu_t *menu, const menu_item_t *item);

/* Applies a numeric value with backup + validation (restores on failure). */
static bool apply_num(menu_t *menu, const menu_item_t *item, uint32_t value)
{
    backup_field(menu, item);
    item_write_num(menu, item, value);
    return validate_field(menu, item);
}

static bool cycle_enum(menu_t *menu, const menu_item_t *item, int direction)
{
    uint32_t current = item_read_num(menu, item);
    int index = 0;
    for (int i = 0; i < item->name_count; i++) {
        if (enum_value(item, i) == current) {
            index = i;
            break;
        }
    }
    index = (index + direction + item->name_count) % item->name_count;

    apply_num(menu, item, enum_value(item, index));
    return true;
}

/* LEFT/RIGHT adjust the focused value in place. */
static bool adjust_value(menu_t *menu, int direction)
{
    const menu_item_t *item = current_item(menu);
    if (item == NULL) {
        return false;
    }

    switch (item->type) {
    case MENU_ITEM_ENUM:
        return cycle_enum(menu, item, direction);

    case MENU_ITEM_BOOL:
        return apply_num(menu, item, item_read_num(menu, item) ? 0 : 1);

    case MENU_ITEM_UINT: {
        int64_t value = (int64_t)item_read_num(menu, item) + direction;
        if (value < (int64_t)item->min) {
            value = (int64_t)item->min;
        }
        if (value > (int64_t)item->max) {
            value = (int64_t)item->max;
        }
        if ((uint32_t)value == item_read_num(menu, item)) {
            return false;
        }
        return apply_num(menu, item, (uint32_t)value);
    }

    default:
        return false;
    }
}

static bool confirm_action(menu_t *menu, menu_action_t action, uint32_t now_ms)
{
    switch (action) {
    case MENU_ACTION_SAVE_EXIT:
        if (menu->save_cb != NULL && menu->save_cb(&menu->draft, menu->cb_ctx)) {
            menu->saved = menu->draft;
            set_status(menu, "Configuration saved");
            menu->exit_pending = true;
            menu->exit_at_ms = now_ms + 1200;
        } else {
            set_status(menu, "Save failed: NVS write error");
            menu->state = menu->page < 0 ? MENU_STATE_MAIN : MENU_STATE_PAGE;
        }
        return true;

    case MENU_ACTION_DISCARD_EXIT:
        menu->draft = menu->saved;
        set_status(menu, "Changes discarded");
        menu->exit_pending = true;
        menu->exit_at_ms = now_ms + 800;
        return true;

    case MENU_ACTION_FACTORY_RESET:
        if (menu->reset_cb != NULL && menu->reset_cb(menu->cb_ctx)) {
            config_set_defaults(&menu->draft);
            menu->saved = menu->draft;
            set_status(menu, "Factory reset done");
            menu->exit_pending = true;
            menu->exit_at_ms = now_ms + 1500;
        } else {
            set_status(menu, "Factory reset failed");
            menu->state = MENU_STATE_PAGE;
        }
        return true;

    default:
        return false;
    }
}

static bool handle_confirm_key(menu_t *menu, int key, uint32_t now_ms)
{
    if (key == 'y' || key == 'Y') {
        return confirm_action(menu, menu->confirm_action, now_ms);
    }
    if (key == 'n' || key == 'N' || key == MENU_KEY_ESC) {
        menu->state = menu->page < 0 ? MENU_STATE_MAIN : MENU_STATE_PAGE;
        clear_status(menu);
        return true;
    }
    return false;
}

static bool activate_item(menu_t *menu, uint32_t now_ms)
{
    const menu_item_t *item = current_item(menu);
    if (item == NULL) {
        return false;
    }

    switch (item->type) {
    case MENU_ITEM_PAGE:
        if ((int)item->offset >= 0 && (int)item->offset < PAGE_COUNT) {
            menu->page = (int)item->offset;
            menu->selected = 0;
            menu->state = MENU_STATE_PAGE;
            clear_status(menu);
            return true;
        }
        return false;

    case MENU_ITEM_TEXT:
    case MENU_ITEM_PASSWORD:
    case MENU_ITEM_UINT:
        begin_edit(menu, item, menu->selected);
        return true;

    case MENU_ITEM_BOOL:
        backup_field(menu, item);
        item_write_num(menu, item, item_read_num(menu, item) ? 0 : 1);
        validate_field(menu, item);
        return true;

    case MENU_ITEM_ENUM:
        return cycle_enum(menu, item, +1);

    case MENU_ITEM_ACTION:
        switch (item->action) {
        case MENU_ACTION_SAVE_EXIT:
        case MENU_ACTION_DISCARD_EXIT:
        case MENU_ACTION_FACTORY_RESET:
            menu->confirm_action = item->action;
            menu->state = MENU_STATE_CONFIRM;
            clear_status(menu);
            return true;
        case MENU_ACTION_CONNECT:
            set_status(menu, "Connect is available from P7");
            return true;
        case MENU_ACTION_SCAN:
            menu->state = MENU_STATE_SCAN;
            menu->scan.scanning = true;
            menu->scan.count = 0;
            menu->scan.selected = 0;
            menu->scan_request = true;
            clear_status(menu);
            return true;
        case MENU_ACTION_SSH_TEST: {
            char status[128];
            status[0] = '\0';
            bool ok = false;
            if (menu->ssh_test_cb != NULL) {
                ok = menu->ssh_test_cb(&menu->draft, status, sizeof(status),
                                       menu->cb_ctx);
            } else {
                snprintf(status, sizeof(status), "SSH test is not available");
            }
            if (ok && status[0] == '\0') {
                snprintf(status, sizeof(status), "SSH test passed");
            }
            snprintf(menu->status, sizeof(menu->status), "%s%.*s",
                     ok ? "" : "Error: ", (int)(sizeof(menu->status) - 8),
                     status);
            return true;
        }
        case MENU_ACTION_LOGS:
            menu->state = MENU_STATE_LOGS;
            menu->log_offset = 0;
            clear_status(menu);
            return true;
        case MENU_ACTION_FORGET_HOSTKEY:
            if (menu->forget_hostkey_cb != NULL &&
                menu->forget_hostkey_cb(menu->cb_ctx)) {
                snprintf(menu->hostkey, sizeof(menu->hostkey), "%s", "");
                set_status(menu, "Stored host key erased");
            } else {
                set_status(menu, "Could not erase the host key");
            }
            return true;
        case MENU_ACTION_REBOOT:
            if (menu->reboot_cb != NULL) {
                set_status(menu, "Rebooting...");
                menu->reboot_cb(menu->cb_ctx);
            } else {
                set_status(menu, "Reboot is available from P8");
            }
            return true;
        default:
            return false;
        }

    default:
        return false;
    }
}

static bool handle_list_key(menu_t *menu, int key, uint32_t now_ms)
{
    int count = item_count(menu);

    switch (key) {
    case MENU_KEY_UP:
        menu->selected = (menu->selected + count - 1) % count;
        return true;
    case MENU_KEY_DOWN:
        menu->selected = (menu->selected + 1) % count;
        return true;
    case MENU_KEY_LEFT:
        return adjust_value(menu, -1);
    case MENU_KEY_RIGHT:
        return adjust_value(menu, +1);
    case MENU_KEY_ESC:
        if (menu->page >= 0) {
            menu->page = -1;
            menu->selected = 0;
            clear_status(menu);
        } else if (menu_has_unsaved(menu)) {
            menu->confirm_action = MENU_ACTION_DISCARD_EXIT;
            menu->state = MENU_STATE_CONFIRM;
        } else {
            menu->exit_requested = true;
        }
        return true;
    case MENU_KEY_ENTER:
        return activate_item(menu, now_ms);
    default:
        break;
    }

    if (key >= '0' && key <= '9') {
        int wanted = key - '0';
        for (int i = 0; i < count; i++) {
            if (display_number(menu, i) == wanted) {
                menu->selected = i;
                return true;
            }
        }
    }
    return false;
}

static bool handle_scan_key(menu_t *menu, int key)
{
    if (key == MENU_KEY_ESC) {
        menu->state = MENU_STATE_PAGE;
        clear_status(menu);
        return true;
    }

    if (key == 'r' || key == 'R') {
        menu->scan.scanning = true;
        menu->scan.count = 0;
        menu->scan.selected = 0;
        menu->scan_request = true;
        clear_status(menu);
        return true;
    }

    if (menu->scan.scanning || menu->scan.count == 0) {
        return false;
    }

    if (key == MENU_KEY_UP) {
        menu->scan.selected =
            (menu->scan.selected + menu->scan.count - 1) % menu->scan.count;
        return true;
    }
    if (key == MENU_KEY_DOWN) {
        menu->scan.selected = (menu->scan.selected + 1) % menu->scan.count;
        return true;
    }
    if (key >= '1' && key <= '9') {
        int index = key - '1';
        if (index < menu->scan.count) {
            menu->scan.selected = index;
            return true;
        }
        return false;
    }
    if (key == MENU_KEY_ENTER) {
        const wifi_scan_entry_t *entry = &menu->scan.entries[menu->scan.selected];
        snprintf(menu->draft.wifi.ssid, sizeof(menu->draft.wifi.ssid), "%s",
                 entry->ssid);
        if (entry->authmode == 0) {
            menu->draft.wifi.password[0] = '\0';
            set_status(menu, "Open network selected: password cleared");
        } else {
            set_status(menu, "SSID selected: now enter the password");
        }
        menu->state = MENU_STATE_PAGE;
        return true;
    }
    return false;
}

static bool handle_logs_key(menu_t *menu, int key)
{
    if (key == MENU_KEY_ESC) {
        menu->state = MENU_STATE_MAIN;
        menu->log_offset = 0;
        clear_status(menu);
        return true;
    }
    if (key == MENU_KEY_UP) {
        menu->log_offset++;
        return true;
    }
    if (key == MENU_KEY_DOWN) {
        if (menu->log_offset > 0) {
            menu->log_offset--;
        }
        return true;
    }
    if (key == 'c' || key == 'C') {
        if (menu->log_clear_cb != NULL) {
            menu->log_clear_cb(menu->cb_ctx);
        }
        menu->log_offset = 0;
        return true;
    }
    return false;
}

bool menu_handle_key(menu_t *menu, int key, uint32_t now_ms)
{
    if (key == MENU_KEY_NONE || menu->exit_requested) {
        return false;
    }
    menu->last_activity_ms = now_ms;

    switch (menu->state) {
    case MENU_STATE_MAIN:
    case MENU_STATE_PAGE:
        return handle_list_key(menu, key, now_ms);
    case MENU_STATE_EDIT:
        return handle_edit_key(menu, key);
    case MENU_STATE_CONFIRM:
        return handle_confirm_key(menu, key, now_ms);
    case MENU_STATE_SCAN:
        return handle_scan_key(menu, key);
    case MENU_STATE_LOGS:
        return handle_logs_key(menu, key);
    default:
        return false;
    }
}

bool menu_tick(menu_t *menu, uint32_t now_ms)
{
    if (menu->exit_requested) {
        return false;
    }

    if (menu->exit_pending) {
        if ((int32_t)(now_ms - menu->exit_at_ms) >= 0) {
            menu->exit_requested = true;
            return true;
        }
        return false;
    }

    if (menu->timeout_ms > 0 &&
        (uint32_t)(now_ms - menu->last_activity_ms) >= menu->timeout_ms) {
        menu->draft = menu->saved;
        menu->state = MENU_STATE_MAIN;
        menu->page = -1;
        set_status(menu, "Menu timed out - changes discarded");
        menu->exit_pending = true;
        menu->exit_at_ms = now_ms + 900;
        return true;
    }
    return false;
}