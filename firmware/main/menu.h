/*
 * ASCII text menu for the VT100 terminal.
 *
 * The core (menu.c) is free of ESP-IDF dependencies: it renders into a fixed
 * character grid and is driven by decoded keys, so the same code runs on the
 * device and in a PC unit test (menu_test.c).
 *
 * menu_port.c binds it to UART1, the configuration store and the button.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "term_profile.h"
#include "wifi_util.h"

#define MENU_ROWS      24
#define MENU_COLS_MAX  132
#define MENU_SCAN_MAX  16

/* -------------------------------------------------------------------------- */
/* Screen buffer                                                              */
/* -------------------------------------------------------------------------- */

typedef struct {
    char text[MENU_ROWS][MENU_COLS_MAX + 1];
    uint8_t inverse[MENU_ROWS][MENU_COLS_MAX];
    int cols;
} menu_screen_t;

void menu_screen_clear(menu_screen_t *screen, int cols);
void menu_screen_puts(menu_screen_t *screen, int row, int col, const char *text);
void menu_screen_fill(menu_screen_t *screen, int row, int col, int count,
                      char ch, bool inverse);

/* Serialise to a full-screen ANSI redraw (CUP, SGR 7/27 only, no colours).
 * Returns false when the output buffer is too small. */
bool menu_screen_to_ansi(const menu_screen_t *screen, char *out, size_t out_size,
                         size_t *written);

/* Profile-aware variants: VT100 emits ANSI, TeleVideo 910 emits native TVI910
 * sequences. `profile == NULL` selects VT100. */
bool menu_screen_to_stream(const term_profile_t *profile,
                           const menu_screen_t *screen, char *out,
                           size_t out_size, size_t *written);

/* Serialise only the rows that differ from `previous`. `previous == NULL`, or a
 * different column count, forces a full redraw. `rows_changed` receives the
 * number of rows emitted. */
bool menu_screen_diff(const menu_screen_t *previous, const menu_screen_t *current,
                      char *out, size_t out_size, size_t *written,
                      int *rows_changed);

/* Profile-aware diff. `profile == NULL` selects VT100. */
bool menu_screen_diff_ex(const term_profile_t *profile,
                         const menu_screen_t *previous,
                         const menu_screen_t *current, char *out,
                         size_t out_size, size_t *written, int *rows_changed);

/* -------------------------------------------------------------------------- */
/* Keys                                                                       */
/* -------------------------------------------------------------------------- */

enum {
    MENU_KEY_NONE = 0,
    MENU_KEY_UP = 0x100,
    MENU_KEY_DOWN,
    MENU_KEY_LEFT,
    MENU_KEY_RIGHT,
    MENU_KEY_ENTER,
    MENU_KEY_ESC,
    MENU_KEY_BACKSPACE,
    MENU_KEY_REDRAW,   /* Ctrl+L: repaint everything */
};

/* -------------------------------------------------------------------------- */
/* Pages                                                                      */
/* -------------------------------------------------------------------------- */

typedef enum {
    MENU_ITEM_TEXT = 0,
    MENU_ITEM_PASSWORD,
    MENU_ITEM_UINT,
    MENU_ITEM_BOOL,
    MENU_ITEM_ENUM,
    MENU_ITEM_ACTION,
    MENU_ITEM_INFO,
    MENU_ITEM_PAGE,
} menu_item_type_t;

typedef enum {
    MENU_ACTION_NONE = 0,
    MENU_ACTION_SAVE_EXIT,
    MENU_ACTION_DISCARD_EXIT,
    MENU_ACTION_FACTORY_RESET,
    MENU_ACTION_CONNECT,
    MENU_ACTION_REBOOT,
    MENU_ACTION_SCAN,
    MENU_ACTION_SSH_TEST,
    MENU_ACTION_LOGS,
    MENU_ACTION_FORGET_HOSTKEY,
} menu_action_t;

/* Read-only diagnostics fields, selected by `offset` on MENU_ITEM_INFO. */
typedef enum {
    MENU_INFO_UPTIME = 0,
    MENU_INFO_HEAP,
    MENU_INFO_MIN_HEAP,
    MENU_INFO_PSRAM,
    MENU_INFO_UART,
    MENU_INFO_OVF,
    MENU_INFO_SLOT,
    MENU_INFO_VERSION,
    MENU_INFO_WIFI,
    MENU_INFO_WIFI_IP,
    MENU_INFO_WIFI_RSSI,
    MENU_INFO_RECONNECTS,
    MENU_INFO_SSH,
    MENU_INFO_HOSTKEY,
    MENU_INFO_UART_ERRORS,
    MENU_INFO_VT100,
    MENU_INFO_TERM,
} menu_info_t;

typedef struct {
    const char *label;
    menu_item_type_t type;
    size_t offset;               /* offsetof into app_config_t, page index or menu_info_t */
    size_t size;                 /* string capacity, or integer width in bytes */
    const char *const *names;    /* enum value names */
    const uint32_t *values;      /* enum numeric values (NULL = 0,1,2,...) */
    int name_count;
    uint32_t min;
    uint32_t max;
    menu_action_t action;
} menu_item_t;

typedef struct {
    const char *title;
    const menu_item_t *items;
    int item_count;
} menu_page_t;

/* -------------------------------------------------------------------------- */
/* Menu state                                                                 */
/* -------------------------------------------------------------------------- */

typedef enum {
    MENU_STATE_MAIN = 0,
    MENU_STATE_PAGE,
    MENU_STATE_EDIT,
    MENU_STATE_CONFIRM,
    MENU_STATE_SCAN,
    MENU_STATE_LOGS,
} menu_state_t;

#define MENU_LOG_LINES 18
#define MENU_LOG_WIDTH 72

typedef struct {
    wifi_scan_entry_t entries[MENU_SCAN_MAX];
    int count;
    int selected;
    bool scanning;
} menu_scan_t;

typedef struct {
    char state[16];
    char ip[16];
    char gateway[16];
    int8_t rssi;
    uint32_t reconnects;
    char error[64];
} menu_wifi_info_t;

typedef struct {
    char state[16];
    uint32_t rx_bytes;
    uint32_t tx_bytes;
} menu_ssh_info_t;

typedef struct {
    uint32_t uptime_s;
    uint32_t free_heap;
    uint32_t min_heap;
    uint32_t psram_free;
    uint32_t rx_bytes;
    uint32_t tx_bytes;
    uint32_t rx_overflow;
    char slot;          /* 'a', 'b' or '-' */
    bool configured;
    char version[24];
    char term[32];
} menu_diag_t;

typedef struct {
    app_config_t draft;
    app_config_t saved;
    const term_profile_t *profile;
    menu_state_t state;
    int page;                    /* index into the page table, -1 = main */
    int selected;
    int edit_field;
    char edit_buf[160];
    size_t edit_len;
    char edit_backup[160];
    uint32_t edit_backup_num;
    char status[128];
    bool exit_requested;
    bool exit_pending;
    uint32_t exit_at_ms;
    menu_action_t confirm_action;
    uint32_t last_activity_ms;
    uint32_t timeout_ms;
    menu_diag_t diag;
    menu_wifi_info_t wifi;
    menu_ssh_info_t ssh;
    menu_scan_t scan;
    bool scan_request;   /* set when the menu wants a scan to start */

    char hostkey[96];
    uint32_t uart_overflow;
    uint32_t uart_frame;
    uint32_t uart_parity;
    uint32_t vt_utf8;
    uint32_t vt_sequences;

    char log_lines[MENU_LOG_LINES][MENU_LOG_WIDTH];
    int log_count;
    int log_offset; /* 0 = newest line at the top */

    bool (*save_cb)(const app_config_t *cfg, void *ctx);
    bool (*reset_cb)(void *ctx);
    bool (*reboot_cb)(void *ctx);
    bool (*ssh_test_cb)(const app_config_t *cfg, char *status, size_t cap,
                        void *ctx);
    bool (*forget_hostkey_cb)(void *ctx);
    void (*log_clear_cb)(void *ctx);
    void *cb_ctx;
} menu_t;

void menu_init(menu_t *menu, const app_config_t *cfg, uint32_t now_ms);

/* Select the output profile (NULL = VT100). Call after menu_init(). */
void menu_set_profile(menu_t *menu, const term_profile_t *profile);

/* Returns true when the screen needs a redraw. */
bool menu_handle_key(menu_t *menu, int key, uint32_t now_ms);

/* Idle timeout. Returns true when the menu just expired. */
bool menu_tick(menu_t *menu, uint32_t now_ms);

void menu_render(const menu_t *menu, menu_screen_t *screen);

bool menu_has_unsaved(const menu_t *menu);
bool menu_wants_exit(const menu_t *menu);

/* Unit tests: number of failed checks (0 = all passed). */
int menu_test_run(void);

/* -------------------------------------------------------------------------- */
/* Port binding (menu_port.c)                                                 */
/* -------------------------------------------------------------------------- */

/* Starts the menu task. `live_config` must stay valid (it is updated with the
 * saved values after every menu session). */
void menu_start(app_config_t *live_config);

/* Ask the menu task to open the menu (used by the button callback). */
void menu_request_open(void);

/* Ask the menu task to open the factory-reset confirmation. */
void menu_request_factory_reset(void);

bool menu_is_open(void);