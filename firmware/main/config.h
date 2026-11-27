/*
 * Configuration model for ESPSerialSSH.
 *
 * This module is deliberately free of ESP-IDF dependencies so the same code can
 * be unit-tested on a PC with any C99 compiler:
 *
 *     cc -o test_config main/config.c main/config_test.c -I main
 *     ./test_config
 *
 * Persistence lives in config_store.c (NVS, dual slot + sequence + CRC).
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Bump when the on-flash layout changes; config_unpack() back-fills defaults for
 * fields missing in older payloads. */
#define CONFIG_SCHEMA_VERSION 1

/* Field capacities include the terminating NUL. */
#define CFG_SSID_LEN         33
#define CFG_WIFI_PASS_LEN    65
#define CFG_IP_LEN           16
#define CFG_HOSTNAME_LEN     33
#define CFG_SSH_HOST_LEN     256
#define CFG_SSH_USER_LEN     65
#define CFG_SSH_PASS_LEN     129
#define CFG_FINGERPRINT_LEN  96
#define CFG_DEVICE_NAME_LEN  33

typedef enum {
    CFG_PARITY_NONE = 0,
    CFG_PARITY_EVEN,
    CFG_PARITY_ODD,
} cfg_parity_t;

typedef enum {
    CFG_FLOW_NONE = 0,
    CFG_FLOW_XONXOFF,
    CFG_FLOW_RTSCTS,
} cfg_flow_t;

typedef enum {
    CFG_NEWLINE_RAW = 0,
    CFG_NEWLINE_LF_TO_CRLF,
    CFG_NEWLINE_AUTO,
} cfg_newline_t;

typedef enum {
    CFG_BACKSPACE_RAW = 0,
    CFG_BACKSPACE_DEL_TO_BS,
    CFG_BACKSPACE_BS_TO_DEL,
} cfg_backspace_t;

typedef enum {
    CFG_UTF8_REPLACE = 0,
    CFG_UTF8_DROP,
    CFG_UTF8_RAW,
} cfg_utf8_t;

typedef enum {
    CFG_HOSTKEY_STRICT = 0,
    CFG_HOSTKEY_TOFU,
    CFG_HOSTKEY_OFF,
} cfg_hostkey_t;

typedef enum {
    CFG_LOG_ERROR = 0,
    CFG_LOG_WARN,
    CFG_LOG_INFO,
    CFG_LOG_DEBUG,
} cfg_log_t;

typedef struct {
    char ssid[CFG_SSID_LEN];
    char password[CFG_WIFI_PASS_LEN];
    bool auto_reconnect;
    bool dhcp;
    char ip[CFG_IP_LEN];
    char netmask[CFG_IP_LEN];
    char gateway[CFG_IP_LEN];
    char dns[CFG_IP_LEN];
    char hostname[CFG_HOSTNAME_LEN];
    bool power_save;
} cfg_wifi_t;

typedef struct {
    char host[CFG_SSH_HOST_LEN];
    uint16_t port;
    char username[CFG_SSH_USER_LEN];
    char password[CFG_SSH_PASS_LEN];
    bool auto_connect;
    uint16_t keepalive_sec;
    uint16_t connect_timeout_sec;
    cfg_hostkey_t host_key_policy;
    char host_key_fingerprint[CFG_FINGERPRINT_LEN];
    bool legacy_algorithms;
} cfg_ssh_t;

typedef struct {
    uint32_t baud;
    uint8_t data_bits;
    cfg_parity_t parity;
    uint8_t stop_bits;
    cfg_flow_t flow_control;
    uint16_t columns;
    uint16_t rows;
    cfg_newline_t newline_mode;
    cfg_backspace_t backspace_mode;
    cfg_utf8_t utf8_fallback;
} cfg_serial_t;

typedef struct {
    char device_name[CFG_DEVICE_NAME_LEN];
    uint16_t menu_timeout_sec;
    cfg_log_t log_level;
    bool led_enabled;
    uint16_t config_version; /* read-only, filled by load/migrate */
} cfg_system_t;

typedef struct {
    cfg_wifi_t wifi;
    cfg_ssh_t ssh;
    cfg_serial_t serial;
    cfg_system_t system;
} app_config_t;

/* Validation results. Every error maps to an English message suitable for the
 * 80x24 text menu. */
typedef enum {
    CFG_OK = 0,
    CFG_ERR_SSID,
    CFG_ERR_WIFI_PASSWORD,
    CFG_ERR_IP,
    CFG_ERR_NETMASK,
    CFG_ERR_GATEWAY,
    CFG_ERR_DNS,
    CFG_ERR_HOSTNAME,
    CFG_ERR_SSH_HOST,
    CFG_ERR_SSH_PORT,
    CFG_ERR_SSH_USER,
    CFG_ERR_SSH_PASSWORD,
    CFG_ERR_KEEPALIVE,
    CFG_ERR_CONNECT_TIMEOUT,
    CFG_ERR_HOST_KEY_POLICY,
    CFG_ERR_FINGERPRINT,
    CFG_ERR_BAUD,
    CFG_ERR_DATA_BITS,
    CFG_ERR_PARITY,
    CFG_ERR_STOP_BITS,
    CFG_ERR_FLOW_CONTROL,
    CFG_ERR_COLUMNS,
    CFG_ERR_ROWS,
    CFG_ERR_NEWLINE,
    CFG_ERR_BACKSPACE,
    CFG_ERR_UTF8,
    CFG_ERR_DEVICE_NAME,
    CFG_ERR_MENU_TIMEOUT,
    CFG_ERR_LOG_LEVEL,
    CFG_ERR_VERSION,
    CFG_ERR_CORRUPT,
    CFG_ERR_NO_SPACE,
    CFG_ERR_INVALID_ARG,
} cfg_err_t;

/* Largest payload config_pack() can produce. */
#define CONFIG_PACK_MAX 900

void config_set_defaults(app_config_t *cfg);

cfg_err_t config_validate(const app_config_t *cfg, char *reason, size_t reason_size);
const char *config_err_message(cfg_err_t err);

/* True when the minimum set of fields needed for an automatic connection is
 * present and valid. */
bool config_is_configured(const app_config_t *cfg);

/* Serialise to a portable little-endian blob. Returns the number of bytes
 * written, or 0 when the buffer is too small. */
size_t config_pack(const app_config_t *cfg, uint8_t *out, size_t out_size);

/* Parse a blob. Fields missing from older payloads keep their defaults, which is
 * how schema migration works. */
cfg_err_t config_unpack(app_config_t *cfg, const uint8_t *data, size_t len,
                        uint16_t schema_version);

uint32_t config_crc32(const void *data, size_t len);

/* Write a fixed-width mask for secrets; never echoes any character of the
 * input, so the length cannot leak either. */
void config_redact(const char *secret, char *out, size_t out_size);

/* Password-free one-line summary for logs and the diagnostics page. */
void config_describe(const app_config_t *cfg, char *out, size_t out_size);

/* Unit tests: returns the number of failed checks (0 = all passed). */
int config_test_run(void);