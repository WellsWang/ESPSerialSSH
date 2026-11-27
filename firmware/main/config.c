#include "config.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* -------------------------------------------------------------------------- */
/* Small helpers                                                              */
/* -------------------------------------------------------------------------- */

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static bool is_alpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool is_hex(char c)
{
    return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

/* Printable ASCII, or a UTF-8 continuation/lead byte (>= 0x80). */
static bool is_text_byte(char c)
{
    unsigned char u = (unsigned char)c;
    return (u >= 0x20 && u <= 0x7E) || u >= 0x80;
}

static bool is_text(const char *s)
{
    for (; *s; s++) {
        if (!is_text_byte(*s)) {
            return false;
        }
    }
    return true;
}

static bool is_dns_name(const char *s)
{
    size_t len = strlen(s);
    if (len == 0 || len > 253) {
        return false;
    }

    size_t label = 0;
    for (size_t i = 0; i < len; i++) {
        char c = s[i];
        if (c == '.') {
            if (label == 0) {
                return false; /* empty label */
            }
            label = 0;
            continue;
        }
        if (!is_alpha(c) && !is_digit(c) && c != '-') {
            return false;
        }
        if (++label > 63) {
            return false;
        }
    }
    return label > 0;
}

static bool is_ipv4(const char *s)
{
    int parts = 0;
    const char *p = s;

    while (*p) {
        if (parts == 4 || !is_digit(*p)) {
            return false;
        }
        int value = 0;
        int digits = 0;
        while (is_digit(*p)) {
            if (++digits > 3) {
                return false;
            }
            value = value * 10 + (*p - '0');
            p++;
        }
        if (value > 255) {
            return false;
        }
        parts++;
        if (*p == '.') {
            p++;
            if (*p == '\0') {
                return false; /* trailing dot */
            }
        } else if (*p != '\0') {
            return false;
        }
    }
    return parts == 4;
}

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (cap == 0) {
        return;
    }
    size_t len = strlen(src);
    if (len >= cap) {
        len = cap - 1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static cfg_err_t fail(cfg_err_t err, char *reason, size_t reason_size,
                      const char *fmt, ...)
{
    if (reason != NULL && reason_size > 0) {
        va_list args;
        va_start(args, fmt);
        vsnprintf(reason, reason_size, fmt, args);
        va_end(args);
    }
    return err;
}

/* -------------------------------------------------------------------------- */
/* Defaults                                                                   */
/* -------------------------------------------------------------------------- */

void config_set_defaults(app_config_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));

    /* Wi-Fi: unconfigured, DHCP, auto reconnect on. */
    cfg->wifi.auto_reconnect = true;
    cfg->wifi.dhcp = true;
    copy_str(cfg->wifi.hostname, sizeof(cfg->wifi.hostname), "espserialssh");
    cfg->wifi.power_save = false;

    /* SSH: unconfigured, port 22, auto connect on, TOFU, 30 s keepalive. */
    cfg->ssh.port = 22;
    cfg->ssh.auto_connect = true;
    cfg->ssh.keepalive_sec = 30;
    cfg->ssh.connect_timeout_sec = 15;
    cfg->ssh.host_key_policy = CFG_HOSTKEY_TOFU;
    cfg->ssh.legacy_algorithms = false;

    /* Serial: 9600 8N1, no flow control, 80x24. */
    cfg->serial.baud = 9600;
    cfg->serial.data_bits = 8;
    cfg->serial.parity = CFG_PARITY_NONE;
    cfg->serial.stop_bits = 1;
    cfg->serial.flow_control = CFG_FLOW_NONE;
    cfg->serial.columns = 80;
    cfg->serial.rows = 24;
    cfg->serial.newline_mode = CFG_NEWLINE_LF_TO_CRLF;
    cfg->serial.backspace_mode = CFG_BACKSPACE_RAW;
    cfg->serial.utf8_fallback = CFG_UTF8_REPLACE;

    /* System. */
    copy_str(cfg->system.device_name, sizeof(cfg->system.device_name),
             "ESPSerialSSH");
    cfg->system.menu_timeout_sec = 600;
    cfg->system.log_level = CFG_LOG_INFO;
    cfg->system.led_enabled = true;
    cfg->system.config_version = CONFIG_SCHEMA_VERSION;
}

/* -------------------------------------------------------------------------- */
/* Validation                                                                 */
/* -------------------------------------------------------------------------- */

const char *config_err_message(cfg_err_t err)
{
    switch (err) {
    case CFG_OK:                 return "ok";
    case CFG_ERR_SSID:           return "SSID must be 1-32 printable bytes";
    case CFG_ERR_WIFI_PASSWORD:  return "Wi-Fi password must be 8-63 chars or 64 hex digits";
    case CFG_ERR_IP:             return "static IP address is not valid IPv4";
    case CFG_ERR_NETMASK:        return "netmask is not valid IPv4";
    case CFG_ERR_GATEWAY:        return "gateway is not valid IPv4";
    case CFG_ERR_DNS:            return "DNS is not valid IPv4 (or leave empty)";
    case CFG_ERR_HOSTNAME:       return "hostname must be 1-32 letters, digits or '-'";
    case CFG_ERR_SSH_HOST:       return "SSH host must be a name or IPv4, 1-255 chars";
    case CFG_ERR_SSH_PORT:       return "SSH port must be 1-65535";
    case CFG_ERR_SSH_USER:       return "SSH user must be 1-64 chars without spaces";
    case CFG_ERR_SSH_PASSWORD:   return "SSH password must be at most 128 chars";
    case CFG_ERR_KEEPALIVE:      return "keepalive must be 0-300 s (0 = off)";
    case CFG_ERR_CONNECT_TIMEOUT:return "connect timeout must be 5-60 s";
    case CFG_ERR_HOST_KEY_POLICY:return "host key policy must be strict, tofu or off";
    case CFG_ERR_FINGERPRINT:    return "fingerprint must be empty or at most 95 chars";
    case CFG_ERR_BAUD:           return "baud must be 9600/19200/38400/57600/115200";
    case CFG_ERR_DATA_BITS:      return "data bits must be 7 or 8";
    case CFG_ERR_PARITY:         return "parity must be none, even or odd";
    case CFG_ERR_STOP_BITS:      return "stop bits must be 1 or 2";
    case CFG_ERR_FLOW_CONTROL:   return "flow control must be none (this release)";
    case CFG_ERR_COLUMNS:        return "columns must be 80 or 132";
    case CFG_ERR_ROWS:           return "rows must be 24";
    case CFG_ERR_NEWLINE:        return "newline mode must be raw, lf_to_crlf or auto";
    case CFG_ERR_BACKSPACE:      return "backspace mode must be raw, del_to_bs or bs_to_del";
    case CFG_ERR_UTF8:           return "utf8 fallback must be replace, drop or raw";
    case CFG_ERR_DEVICE_NAME:    return "device name must be 1-32 printable chars";
    case CFG_ERR_MENU_TIMEOUT:   return "menu timeout must be 60-3600 s";
    case CFG_ERR_LOG_LEVEL:      return "log level must be error, warn, info or debug";
    case CFG_ERR_VERSION:        return "configuration was written by a newer firmware";
    case CFG_ERR_CORRUPT:        return "configuration is corrupt";
    case CFG_ERR_NO_SPACE:       return "no space left in NVS";
    case CFG_ERR_INVALID_ARG:    return "invalid argument";
    default:                     return "unknown error";
    }
}

static cfg_err_t validate_wifi(const cfg_wifi_t *wifi, char *reason,
                               size_t reason_size)
{
    size_t ssid_len = strlen(wifi->ssid);
    size_t pass_len = strlen(wifi->password);

    if (ssid_len > 32) {
        return fail(CFG_ERR_SSID, reason, reason_size,
                    "SSID is %u bytes, limit is 32", (unsigned)ssid_len);
    }
    if (ssid_len > 0 && !is_text(wifi->ssid)) {
        return fail(CFG_ERR_SSID, reason, reason_size,
                    "SSID contains control characters");
    }

    if (pass_len > 0 && pass_len < 8) {
        return fail(CFG_ERR_WIFI_PASSWORD, reason, reason_size,
                    "Wi-Fi password is %u chars, minimum is 8", (unsigned)pass_len);
    }
    if (pass_len > 63) {
        if (pass_len != 64) {
            return fail(CFG_ERR_WIFI_PASSWORD, reason, reason_size,
                        "Wi-Fi password is %u chars, use 8-63 or 64 hex",
                        (unsigned)pass_len);
        }
        for (size_t i = 0; i < pass_len; i++) {
            if (!is_hex(wifi->password[i])) {
                return fail(CFG_ERR_WIFI_PASSWORD, reason, reason_size,
                            "64-char Wi-Fi password must be hexadecimal");
            }
        }
    }

    if (!wifi->dhcp) {
        if (!is_ipv4(wifi->ip)) {
            return fail(CFG_ERR_IP, reason, reason_size,
                        "static IP \"%s\" is not valid IPv4", wifi->ip);
        }
        if (!is_ipv4(wifi->netmask)) {
            return fail(CFG_ERR_NETMASK, reason, reason_size,
                        "netmask \"%s\" is not valid IPv4", wifi->netmask);
        }
        if (!is_ipv4(wifi->gateway)) {
            return fail(CFG_ERR_GATEWAY, reason, reason_size,
                        "gateway \"%s\" is not valid IPv4", wifi->gateway);
        }
    }
    if (wifi->dns[0] != '\0' && !is_ipv4(wifi->dns)) {
        return fail(CFG_ERR_DNS, reason, reason_size,
                    "DNS \"%s\" is not valid IPv4", wifi->dns);
    }

    size_t host_len = strlen(wifi->hostname);
    if (host_len == 0 || host_len > 32 || !is_dns_name(wifi->hostname)) {
        return fail(CFG_ERR_HOSTNAME, reason, reason_size,
                    "hostname \"%s\" is not valid", wifi->hostname);
    }

    return CFG_OK;
}

static cfg_err_t validate_ssh(const cfg_ssh_t *ssh, char *reason,
                              size_t reason_size)
{
    size_t host_len = strlen(ssh->host);
    if (host_len > 255) {
        return fail(CFG_ERR_SSH_HOST, reason, reason_size,
                    "SSH host is %u chars, limit is 255", (unsigned)host_len);
    }
    if (host_len > 0 && !is_ipv4(ssh->host) && !is_dns_name(ssh->host)) {
        return fail(CFG_ERR_SSH_HOST, reason, reason_size,
                    "SSH host \"%s\" is not a name or IPv4", ssh->host);
    }

    if (ssh->port == 0) {
        return fail(CFG_ERR_SSH_PORT, reason, reason_size,
                    "SSH port 0 is not usable");
    }

    size_t user_len = strlen(ssh->username);
    if (user_len > 64) {
        return fail(CFG_ERR_SSH_USER, reason, reason_size,
                    "SSH user is %u chars, limit is 64", (unsigned)user_len);
    }
    for (size_t i = 0; i < user_len; i++) {
        char c = ssh->username[i];
        if (c == ' ' || (unsigned char)c < 0x21 || (unsigned char)c > 0x7E) {
            return fail(CFG_ERR_SSH_USER, reason, reason_size,
                        "SSH user contains an invalid character");
        }
    }

    if (strlen(ssh->password) > 128) {
        return fail(CFG_ERR_SSH_PASSWORD, reason, reason_size,
                    "SSH password is longer than 128 chars");
    }

    if (ssh->keepalive_sec > 300) {
        return fail(CFG_ERR_KEEPALIVE, reason, reason_size,
                    "keepalive %u s is above 300", (unsigned)ssh->keepalive_sec);
    }
    if (ssh->connect_timeout_sec < 5 || ssh->connect_timeout_sec > 60) {
        return fail(CFG_ERR_CONNECT_TIMEOUT, reason, reason_size,
                    "connect timeout %u s is outside 5-60",
                    (unsigned)ssh->connect_timeout_sec);
    }
    if (ssh->host_key_policy != CFG_HOSTKEY_STRICT &&
        ssh->host_key_policy != CFG_HOSTKEY_TOFU &&
        ssh->host_key_policy != CFG_HOSTKEY_OFF) {
        return fail(CFG_ERR_HOST_KEY_POLICY, reason, reason_size,
                    "host key policy value %d is unknown",
                    (int)ssh->host_key_policy);
    }
    if (strlen(ssh->host_key_fingerprint) > 95) {
        return fail(CFG_ERR_FINGERPRINT, reason, reason_size,
                    "fingerprint is longer than 95 chars");
    }

    return CFG_OK;
}

static bool baud_supported(uint32_t baud)
{
    switch (baud) {
    case 9600:
    case 19200:
    case 38400:
    case 57600:
    case 115200:
        return true;
    default:
        return false;
    }
}

static cfg_err_t validate_serial(const cfg_serial_t *serial, char *reason,
                                 size_t reason_size)
{
    if (!baud_supported(serial->baud)) {
        return fail(CFG_ERR_BAUD, reason, reason_size,
                    "baud %u is not supported", (unsigned)serial->baud);
    }
    if (serial->data_bits != 7 && serial->data_bits != 8) {
        return fail(CFG_ERR_DATA_BITS, reason, reason_size,
                    "data bits %u is not 7 or 8", (unsigned)serial->data_bits);
    }
    if (serial->parity != CFG_PARITY_NONE &&
        serial->parity != CFG_PARITY_EVEN &&
        serial->parity != CFG_PARITY_ODD) {
        return fail(CFG_ERR_PARITY, reason, reason_size,
                    "parity value %d is unknown", (int)serial->parity);
    }
    if (serial->stop_bits != 1 && serial->stop_bits != 2) {
        return fail(CFG_ERR_STOP_BITS, reason, reason_size,
                    "stop bits %u is not 1 or 2", (unsigned)serial->stop_bits);
    }
    if (serial->flow_control != CFG_FLOW_NONE) {
        return fail(CFG_ERR_FLOW_CONTROL, reason, reason_size,
                    "flow control is not supported in this release");
    }
    if (serial->columns != 80 && serial->columns != 132) {
        return fail(CFG_ERR_COLUMNS, reason, reason_size,
                    "columns %u is not 80 or 132", (unsigned)serial->columns);
    }
    if (serial->rows != 24) {
        return fail(CFG_ERR_ROWS, reason, reason_size,
                    "rows %u is not 24", (unsigned)serial->rows);
    }
    if (serial->newline_mode != CFG_NEWLINE_RAW &&
        serial->newline_mode != CFG_NEWLINE_LF_TO_CRLF &&
        serial->newline_mode != CFG_NEWLINE_AUTO) {
        return fail(CFG_ERR_NEWLINE, reason, reason_size,
                    "newline mode %d is unknown", (int)serial->newline_mode);
    }
    if (serial->backspace_mode != CFG_BACKSPACE_RAW &&
        serial->backspace_mode != CFG_BACKSPACE_DEL_TO_BS &&
        serial->backspace_mode != CFG_BACKSPACE_BS_TO_DEL) {
        return fail(CFG_ERR_BACKSPACE, reason, reason_size,
                    "backspace mode %d is unknown", (int)serial->backspace_mode);
    }
    if (serial->utf8_fallback != CFG_UTF8_REPLACE &&
        serial->utf8_fallback != CFG_UTF8_DROP &&
        serial->utf8_fallback != CFG_UTF8_RAW) {
        return fail(CFG_ERR_UTF8, reason, reason_size,
                    "utf8 fallback %d is unknown", (int)serial->utf8_fallback);
    }
    return CFG_OK;
}

static cfg_err_t validate_system(const cfg_system_t *system, char *reason,
                                 size_t reason_size)
{
    size_t name_len = strlen(system->device_name);
    if (name_len == 0 || name_len > 32 || !is_text(system->device_name)) {
        return fail(CFG_ERR_DEVICE_NAME, reason, reason_size,
                    "device name must be 1-32 printable chars");
    }
    if (system->menu_timeout_sec < 60 || system->menu_timeout_sec > 3600) {
        return fail(CFG_ERR_MENU_TIMEOUT, reason, reason_size,
                    "menu timeout %u s is outside 60-3600",
                    (unsigned)system->menu_timeout_sec);
    }
    if (system->log_level != CFG_LOG_ERROR &&
        system->log_level != CFG_LOG_WARN &&
        system->log_level != CFG_LOG_INFO &&
        system->log_level != CFG_LOG_DEBUG) {
        return fail(CFG_ERR_LOG_LEVEL, reason, reason_size,
                    "log level %d is unknown", (int)system->log_level);
    }
    return CFG_OK;
}

cfg_err_t config_validate(const app_config_t *cfg, char *reason,
                          size_t reason_size)
{
    if (reason != NULL && reason_size > 0) {
        reason[0] = '\0';
    }
    if (cfg == NULL) {
        return fail(CFG_ERR_INVALID_ARG, reason, reason_size, "null config");
    }

    cfg_err_t err = validate_wifi(&cfg->wifi, reason, reason_size);
    if (err != CFG_OK) {
        return err;
    }
    err = validate_ssh(&cfg->ssh, reason, reason_size);
    if (err != CFG_OK) {
        return err;
    }
    err = validate_serial(&cfg->serial, reason, reason_size);
    if (err != CFG_OK) {
        return err;
    }
    return validate_system(&cfg->system, reason, reason_size);
}

bool config_is_configured(const app_config_t *cfg)
{
    if (cfg == NULL) {
        return false;
    }
    if (cfg->wifi.ssid[0] == '\0' || cfg->ssh.host[0] == '\0' ||
        cfg->ssh.username[0] == '\0') {
        return false;
    }
    return config_validate(cfg, NULL, 0) == CFG_OK;
}

/* -------------------------------------------------------------------------- */
/* Serialisation                                                              */
/* -------------------------------------------------------------------------- */

typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t len;
    bool overflow;
} writer_t;

static void w_u8(writer_t *w, uint8_t value)
{
    if (w->len + 1 > w->cap) {
        w->overflow = true;
        return;
    }
    w->buf[w->len++] = value;
}

static void w_u16(writer_t *w, uint16_t value)
{
    w_u8(w, (uint8_t)(value & 0xFF));
    w_u8(w, (uint8_t)(value >> 8));
}

static void w_u32(writer_t *w, uint32_t value)
{
    w_u8(w, (uint8_t)(value & 0xFF));
    w_u8(w, (uint8_t)((value >> 8) & 0xFF));
    w_u8(w, (uint8_t)((value >> 16) & 0xFF));
    w_u8(w, (uint8_t)((value >> 24) & 0xFF));
}

static void w_str(writer_t *w, const char *s)
{
    size_t len = strlen(s);
    if (len > 255) {
        len = 255;
    }
    w_u8(w, (uint8_t)len);
    for (size_t i = 0; i < len; i++) {
        w_u8(w, (uint8_t)s[i]);
    }
}

size_t config_pack(const app_config_t *cfg, uint8_t *out, size_t out_size)
{
    if (cfg == NULL || out == NULL) {
        return 0;
    }

    writer_t w = { out, out_size, 0, false };

    w_u8(&w, CONFIG_SCHEMA_VERSION);

    /* wifi */
    w_str(&w, cfg->wifi.ssid);
    w_str(&w, cfg->wifi.password);
    w_u8(&w, cfg->wifi.auto_reconnect ? 1 : 0);
    w_u8(&w, cfg->wifi.dhcp ? 1 : 0);
    w_str(&w, cfg->wifi.ip);
    w_str(&w, cfg->wifi.netmask);
    w_str(&w, cfg->wifi.gateway);
    w_str(&w, cfg->wifi.dns);
    w_str(&w, cfg->wifi.hostname);
    w_u8(&w, cfg->wifi.power_save ? 1 : 0);

    /* ssh */
    w_str(&w, cfg->ssh.host);
    w_u16(&w, cfg->ssh.port);
    w_str(&w, cfg->ssh.username);
    w_str(&w, cfg->ssh.password);
    w_u8(&w, cfg->ssh.auto_connect ? 1 : 0);
    w_u16(&w, cfg->ssh.keepalive_sec);
    w_u16(&w, cfg->ssh.connect_timeout_sec);
    w_u8(&w, (uint8_t)cfg->ssh.host_key_policy);
    w_str(&w, cfg->ssh.host_key_fingerprint);
    w_u8(&w, cfg->ssh.legacy_algorithms ? 1 : 0);

    /* serial */
    w_u32(&w, cfg->serial.baud);
    w_u8(&w, cfg->serial.data_bits);
    w_u8(&w, (uint8_t)cfg->serial.parity);
    w_u8(&w, cfg->serial.stop_bits);
    w_u8(&w, (uint8_t)cfg->serial.flow_control);
    w_u16(&w, cfg->serial.columns);
    w_u16(&w, cfg->serial.rows);
    w_u8(&w, (uint8_t)cfg->serial.newline_mode);
    w_u8(&w, (uint8_t)cfg->serial.backspace_mode);
    w_u8(&w, (uint8_t)cfg->serial.utf8_fallback);

    /* system */
    w_str(&w, cfg->system.device_name);
    w_u16(&w, cfg->system.menu_timeout_sec);
    w_u8(&w, (uint8_t)cfg->system.log_level);
    w_u8(&w, cfg->system.led_enabled ? 1 : 0);

    return w.overflow ? 0 : w.len;
}

typedef struct {
    const uint8_t *buf;
    size_t len;
    size_t pos;
    bool truncated;
} reader_t;

static uint8_t r_u8(reader_t *r)
{
    if (r->pos + 1 > r->len) {
        r->truncated = true;
        return 0;
    }
    return r->buf[r->pos++];
}

static uint16_t r_u16(reader_t *r)
{
    uint16_t lo = r_u8(r);
    uint16_t hi = r_u8(r);
    return (uint16_t)(lo | (hi << 8));
}

static uint32_t r_u32(reader_t *r)
{
    uint32_t b0 = r_u8(r);
    uint32_t b1 = r_u8(r);
    uint32_t b2 = r_u8(r);
    uint32_t b3 = r_u8(r);
    return b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
}

/*
 * Value readers that keep the caller's fallback when the payload ends in the
 * middle of a field. This is what lets an older, shorter payload migrate: the
 * fields it does not contain keep their defaults instead of being zeroed.
 */
static uint8_t rd_u8(reader_t *r, uint8_t fallback)
{
    if (r->truncated) {
        return fallback;
    }
    uint8_t value = r_u8(r);
    return r->truncated ? fallback : value;
}

static uint16_t rd_u16(reader_t *r, uint16_t fallback)
{
    if (r->truncated) {
        return fallback;
    }
    uint16_t value = r_u16(r);
    return r->truncated ? fallback : value;
}

static uint32_t rd_u32(reader_t *r, uint32_t fallback)
{
    if (r->truncated) {
        return fallback;
    }
    uint32_t value = r_u32(r);
    return r->truncated ? fallback : value;
}

static void r_str(reader_t *r, char *dst, size_t cap)
{
    uint8_t len = r_u8(r);
    if (r->truncated) {
        return;
    }
    if (r->pos + len > r->len) {
        r->truncated = true;
        return;
    }
    size_t copy = (len < cap - 1) ? len : cap - 1;
    memcpy(dst, r->buf + r->pos, copy);
    dst[copy] = '\0';
    r->pos += len;
}

cfg_err_t config_unpack(app_config_t *cfg, const uint8_t *data, size_t len,
                        uint16_t schema_version)
{
    if (cfg == NULL || (data == NULL && len > 0)) {
        return CFG_ERR_INVALID_ARG;
    }

    config_set_defaults(cfg);

    reader_t r = { data, len, 0, len == 0 };

    uint8_t payload_version = r_u8(&r);
    if (r.truncated) {
        return CFG_ERR_CORRUPT;
    }
    if (payload_version != (uint8_t)schema_version) {
        return CFG_ERR_VERSION;
    }
    if (schema_version > CONFIG_SCHEMA_VERSION) {
        return CFG_ERR_VERSION;
    }

    /* wifi */
    r_str(&r, cfg->wifi.ssid, sizeof(cfg->wifi.ssid));
    r_str(&r, cfg->wifi.password, sizeof(cfg->wifi.password));
    cfg->wifi.auto_reconnect = rd_u8(&r, cfg->wifi.auto_reconnect ? 1 : 0) != 0;
    cfg->wifi.dhcp = rd_u8(&r, cfg->wifi.dhcp ? 1 : 0) != 0;
    r_str(&r, cfg->wifi.ip, sizeof(cfg->wifi.ip));
    r_str(&r, cfg->wifi.netmask, sizeof(cfg->wifi.netmask));
    r_str(&r, cfg->wifi.gateway, sizeof(cfg->wifi.gateway));
    r_str(&r, cfg->wifi.dns, sizeof(cfg->wifi.dns));
    r_str(&r, cfg->wifi.hostname, sizeof(cfg->wifi.hostname));
    cfg->wifi.power_save = rd_u8(&r, cfg->wifi.power_save ? 1 : 0) != 0;

    /* ssh */
    r_str(&r, cfg->ssh.host, sizeof(cfg->ssh.host));
    cfg->ssh.port = rd_u16(&r, cfg->ssh.port);
    r_str(&r, cfg->ssh.username, sizeof(cfg->ssh.username));
    r_str(&r, cfg->ssh.password, sizeof(cfg->ssh.password));
    cfg->ssh.auto_connect = rd_u8(&r, cfg->ssh.auto_connect ? 1 : 0) != 0;
    cfg->ssh.keepalive_sec = rd_u16(&r, cfg->ssh.keepalive_sec);
    cfg->ssh.connect_timeout_sec = rd_u16(&r, cfg->ssh.connect_timeout_sec);
    cfg->ssh.host_key_policy = (cfg_hostkey_t)rd_u8(&r, (uint8_t)cfg->ssh.host_key_policy);
    r_str(&r, cfg->ssh.host_key_fingerprint, sizeof(cfg->ssh.host_key_fingerprint));
    cfg->ssh.legacy_algorithms = rd_u8(&r, cfg->ssh.legacy_algorithms ? 1 : 0) != 0;

    /* serial */
    cfg->serial.baud = rd_u32(&r, cfg->serial.baud);
    cfg->serial.data_bits = rd_u8(&r, cfg->serial.data_bits);
    cfg->serial.parity = (cfg_parity_t)rd_u8(&r, (uint8_t)cfg->serial.parity);
    cfg->serial.stop_bits = rd_u8(&r, cfg->serial.stop_bits);
    cfg->serial.flow_control = (cfg_flow_t)rd_u8(&r, (uint8_t)cfg->serial.flow_control);
    cfg->serial.columns = rd_u16(&r, cfg->serial.columns);
    cfg->serial.rows = rd_u16(&r, cfg->serial.rows);
    cfg->serial.newline_mode = (cfg_newline_t)rd_u8(&r, (uint8_t)cfg->serial.newline_mode);
    cfg->serial.backspace_mode = (cfg_backspace_t)rd_u8(&r, (uint8_t)cfg->serial.backspace_mode);
    cfg->serial.utf8_fallback = (cfg_utf8_t)rd_u8(&r, (uint8_t)cfg->serial.utf8_fallback);

    /* system */
    r_str(&r, cfg->system.device_name, sizeof(cfg->system.device_name));
    cfg->system.menu_timeout_sec = rd_u16(&r, cfg->system.menu_timeout_sec);
    cfg->system.log_level = (cfg_log_t)rd_u8(&r, (uint8_t)cfg->system.log_level);
    cfg->system.led_enabled = rd_u8(&r, cfg->system.led_enabled ? 1 : 0) != 0;

    if (r.truncated) {
        /* A shorter payload is only acceptable as an older schema version; a
         * truncated current-version payload means the blob is damaged. */
        if (schema_version < CONFIG_SCHEMA_VERSION) {
            cfg->system.config_version = CONFIG_SCHEMA_VERSION;
            return CFG_OK;
        }
        return CFG_ERR_CORRUPT;
    }

    cfg->system.config_version = CONFIG_SCHEMA_VERSION;
    return CFG_OK;
}

uint32_t config_crc32(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFu;

    for (size_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int bit = 0; bit < 8; bit++) {
            uint32_t mask = (uint32_t)(-(int32_t)(crc & 1u));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

/* -------------------------------------------------------------------------- */
/* Secret handling and summaries                                              */
/* -------------------------------------------------------------------------- */

void config_redact(const char *secret, char *out, size_t out_size)
{
    if (out == NULL || out_size == 0) {
        return;
    }
    if (secret == NULL || secret[0] == '\0') {
        out[0] = '\0';
        if (out_size > 1) {
            out[1] = '\0';
        }
        return;
    }
    /* Fixed width: reveals neither the value nor its length. */
    copy_str(out, out_size, "********");
}

void config_describe(const app_config_t *cfg, char *out, size_t out_size)
{
    if (out == NULL || out_size == 0) {
        return;
    }
    if (cfg == NULL) {
        snprintf(out, out_size, "(null)");
        return;
    }

    snprintf(out, out_size,
             "name=%s wifi=%s dhcp=%d ip=%s ssh=%s@%s:%u auto=%d keep=%us "
             "serial=%u %u%c%u %ux%u led=%d",
             cfg->system.device_name,
             cfg->wifi.ssid[0] ? cfg->wifi.ssid : "(unset)",
             cfg->wifi.dhcp ? 1 : 0,
             cfg->wifi.dhcp ? "dhcp" : cfg->wifi.ip,
             cfg->ssh.username[0] ? cfg->ssh.username : "(unset)",
             cfg->ssh.host[0] ? cfg->ssh.host : "(unset)",
             (unsigned)cfg->ssh.port,
             cfg->ssh.auto_connect ? 1 : 0,
             (unsigned)cfg->ssh.keepalive_sec,
             (unsigned)cfg->serial.baud,
             (unsigned)cfg->serial.data_bits,
             cfg->serial.parity == CFG_PARITY_NONE ? 'N'
                 : (cfg->serial.parity == CFG_PARITY_EVEN ? 'E' : 'O'),
             (unsigned)cfg->serial.stop_bits,
             (unsigned)cfg->serial.columns,
             (unsigned)cfg->serial.rows,
             cfg->system.led_enabled ? 1 : 0);
}