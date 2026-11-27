/*
 * Unit tests for the configuration model (P2-T01 .. P2-T10).
 *
 * The first half is pure C99 and runs anywhere:
 *
 *     cc -o test_config main/config.c main/config_test.c -I main
 *     ./test_config
 *
 * The second half (behind ESP_PLATFORM) exercises the NVS store on the device:
 * empty load, save/load round trip, damaged-slot recovery, concurrent writers
 * and factory reset.
 */

#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(ESP_PLATFORM)
#include "config_store.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#endif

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

static void expect_error(cfg_err_t actual, cfg_err_t expected, const char *name)
{
    s_checks++;
    if (actual != expected) {
        s_failures++;
        printf("  FAIL %s: expected %s, got %s\n", name,
               config_err_message(expected), config_err_message(actual));
    }
}

static void begin_group(const char *name)
{
    printf("[config-test] %s\n", name);
}

static void end_group(const char *id, int failures_before)
{
    int failed = s_failures - failures_before;
    printf("[config-test] %s: %s\n", id, failed == 0 ? "PASS" : "FAIL");
}

/* Fill every field with a non-default value. */
static void make_full_config(app_config_t *cfg)
{
    config_set_defaults(cfg);
    snprintf(cfg->wifi.ssid, sizeof(cfg->wifi.ssid), "lab-net-5g");
    snprintf(cfg->wifi.password, sizeof(cfg->wifi.password), "wifi-pass-123");
    cfg->wifi.auto_reconnect = false;
    cfg->wifi.dhcp = false;
    snprintf(cfg->wifi.ip, sizeof(cfg->wifi.ip), "192.168.7.42");
    snprintf(cfg->wifi.netmask, sizeof(cfg->wifi.netmask), "255.255.255.0");
    snprintf(cfg->wifi.gateway, sizeof(cfg->wifi.gateway), "192.168.7.1");
    snprintf(cfg->wifi.dns, sizeof(cfg->wifi.dns), "1.1.1.1");
    snprintf(cfg->wifi.hostname, sizeof(cfg->wifi.hostname), "vt100-gw");
    cfg->wifi.power_save = true;

    snprintf(cfg->ssh.host, sizeof(cfg->ssh.host), "server.example.org");
    cfg->ssh.port = 2222;
    snprintf(cfg->ssh.username, sizeof(cfg->ssh.username), "console");
    snprintf(cfg->ssh.password, sizeof(cfg->ssh.password), "ssh-secret-42");
    cfg->ssh.auto_connect = false;
    cfg->ssh.keepalive_sec = 45;
    cfg->ssh.connect_timeout_sec = 20;
    cfg->ssh.host_key_policy = CFG_HOSTKEY_STRICT;
    snprintf(cfg->ssh.host_key_fingerprint, sizeof(cfg->ssh.host_key_fingerprint),
             "SHA256:abcdefghijklmnopqrstuvwxyz0123456789ABCDEFG");
    cfg->ssh.legacy_algorithms = true;

    cfg->serial.baud = 115200;
    cfg->serial.data_bits = 7;
    cfg->serial.parity = CFG_PARITY_EVEN;
    cfg->serial.stop_bits = 2;
    cfg->serial.flow_control = CFG_FLOW_NONE;
    cfg->serial.columns = 132;
    cfg->serial.rows = 24;
    cfg->serial.newline_mode = CFG_NEWLINE_AUTO;
    cfg->serial.backspace_mode = CFG_BACKSPACE_DEL_TO_BS;
    cfg->serial.utf8_fallback = CFG_UTF8_DROP;

    snprintf(cfg->system.device_name, sizeof(cfg->system.device_name), "LAB-VT100");
    cfg->system.menu_timeout_sec = 120;
    cfg->system.log_level = CFG_LOG_DEBUG;
    cfg->system.led_enabled = false;
}

/* A configuration that passes validation, used as the base for negative tests. */
static void make_valid_config(app_config_t *cfg)
{
    config_set_defaults(cfg);
    snprintf(cfg->wifi.ssid, sizeof(cfg->wifi.ssid), "test-net");
    snprintf(cfg->wifi.password, sizeof(cfg->wifi.password), "password123");
    snprintf(cfg->ssh.host, sizeof(cfg->ssh.host), "example.com");
    snprintf(cfg->ssh.username, sizeof(cfg->ssh.username), "user");
    snprintf(cfg->ssh.password, sizeof(cfg->ssh.password), "secret");
}

static void test_defaults(void)
{
    int before = s_failures;
    begin_group("P2-T01 defaults and 'not configured' flag");

    app_config_t cfg;
    config_set_defaults(&cfg);

    check(cfg.serial.baud == 9600, "default baud 9600");
    check(cfg.serial.data_bits == 8 && cfg.serial.parity == CFG_PARITY_NONE &&
          cfg.serial.stop_bits == 1, "default 8N1");
    check(cfg.serial.flow_control == CFG_FLOW_NONE, "default no flow control");
    check(cfg.serial.columns == 80 && cfg.serial.rows == 24, "default 80x24");
    check(cfg.ssh.port == 22, "default ssh port 22");
    check(cfg.ssh.host_key_policy == CFG_HOSTKEY_TOFU, "default TOFU");
    check(cfg.ssh.keepalive_sec == 30, "default keepalive 30");
    check(strcmp(cfg.system.device_name, "ESPSerialSSH") == 0, "default name");
    check(cfg.system.menu_timeout_sec == 600, "default menu timeout");
    check(cfg.system.config_version == CONFIG_SCHEMA_VERSION, "schema version");

    char reason[96];
    check(config_validate(&cfg, reason, sizeof(reason)) == CFG_OK,
          "defaults validate");
    check(!config_is_configured(&cfg), "defaults report 'not configured'");

    end_group("P2-T01", before);
}

static void test_roundtrip(void)
{
    int before = s_failures;
    begin_group("P2-T02 pack/unpack round trip");

    app_config_t original;
    make_full_config(&original);

    uint8_t blob[CONFIG_PACK_MAX];
    size_t len = config_pack(&original, blob, sizeof(blob));
    check(len > 0 && len <= CONFIG_PACK_MAX, "pack produces a payload");

    app_config_t restored;
    cfg_err_t err = config_unpack(&restored, blob, len, CONFIG_SCHEMA_VERSION);
    expect_error(err, CFG_OK, "unpack current payload");
    check(memcmp(&original, &restored, sizeof(original)) == 0,
          "all fields survive the round trip");

    check(strcmp(restored.ssh.host, "server.example.org") == 0, "ssh host kept");
    check(restored.serial.baud == 115200, "baud kept");
    check(restored.serial.parity == CFG_PARITY_EVEN, "parity kept");
    check(restored.ssh.host_key_policy == CFG_HOSTKEY_STRICT, "policy kept");
    check(restored.system.log_level == CFG_LOG_DEBUG, "log level kept");

    check(config_pack(&original, blob, 8) == 0, "short buffer is rejected");

    end_group("P2-T02", before);
}

static void test_validation(void)
{
    int before = s_failures;
    begin_group("P2-T03 field validation");

    app_config_t cfg;
    char reason[96];

    make_valid_config(&cfg);
    check(config_validate(&cfg, reason, sizeof(reason)) == CFG_OK,
          "valid baseline passes");
    check(config_is_configured(&cfg), "valid baseline is configured");

    /* SSID: the fixed 33-byte field bounds the length at 32, so the reachable
     * invalid cases are control characters. */
    make_valid_config(&cfg);
    memset(cfg.wifi.ssid, 'x', 32);
    cfg.wifi.ssid[32] = '\0';
    check(config_validate(&cfg, reason, sizeof(reason)) == CFG_OK,
          "32-byte SSID is the accepted maximum");

    make_valid_config(&cfg);
    snprintf(cfg.wifi.ssid, sizeof(cfg.wifi.ssid), "bad\nssid");
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_SSID,
                 "SSID with a control character");
    check(reason[0] != '\0', "SSID error has a message");

    /* Wi-Fi password */
    make_valid_config(&cfg);
    snprintf(cfg.wifi.password, sizeof(cfg.wifi.password), "short");
    expect_error(config_validate(&cfg, reason, sizeof(reason)),
                 CFG_ERR_WIFI_PASSWORD, "5-char Wi-Fi password");
    make_valid_config(&cfg);
    memset(cfg.wifi.password, 'g', 64);
    cfg.wifi.password[64] = '\0';
    expect_error(config_validate(&cfg, reason, sizeof(reason)),
                 CFG_ERR_WIFI_PASSWORD, "64 non-hex Wi-Fi password");

    /* Static IP block */
    make_valid_config(&cfg);
    cfg.wifi.dhcp = false;
    snprintf(cfg.wifi.ip, sizeof(cfg.wifi.ip), "999.1.1.1");
    snprintf(cfg.wifi.netmask, sizeof(cfg.wifi.netmask), "255.255.255.0");
    snprintf(cfg.wifi.gateway, sizeof(cfg.wifi.gateway), "10.0.0.1");
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_IP,
                 "octet above 255");

    make_valid_config(&cfg);
    cfg.wifi.dhcp = false;
    snprintf(cfg.wifi.ip, sizeof(cfg.wifi.ip), "10.0.0.5");
    snprintf(cfg.wifi.netmask, sizeof(cfg.wifi.netmask), "255.255.255");
    snprintf(cfg.wifi.gateway, sizeof(cfg.wifi.gateway), "10.0.0.1");
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_NETMASK,
                 "three-octet netmask");

    make_valid_config(&cfg);
    cfg.wifi.dhcp = false;
    snprintf(cfg.wifi.ip, sizeof(cfg.wifi.ip), "10.0.0.5");
    snprintf(cfg.wifi.netmask, sizeof(cfg.wifi.netmask), "255.255.255.0");
    snprintf(cfg.wifi.gateway, sizeof(cfg.wifi.gateway), "10.0.0");
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_GATEWAY,
                 "short gateway");

    make_valid_config(&cfg);
    snprintf(cfg.wifi.dns, sizeof(cfg.wifi.dns), "1.2.3.4.5");
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_DNS,
                 "five-octet DNS");

    make_valid_config(&cfg);
    cfg.wifi.hostname[0] = '\0';
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_HOSTNAME,
                 "empty hostname");

    /* SSH */
    make_valid_config(&cfg);
    snprintf(cfg.ssh.host, sizeof(cfg.ssh.host), "bad host!");
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_SSH_HOST,
                 "host with space and bang");

    make_valid_config(&cfg);
    cfg.ssh.port = 0;
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_SSH_PORT,
                 "port 0");

    make_valid_config(&cfg);
    snprintf(cfg.ssh.username, sizeof(cfg.ssh.username), "has space");
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_SSH_USER,
                 "username with space");

    make_valid_config(&cfg);
    memset(cfg.ssh.password, 'p', 129);
    cfg.ssh.password[129] = '\0';
    expect_error(config_validate(&cfg, reason, sizeof(reason)),
                 CFG_ERR_SSH_PASSWORD, "129-char SSH password");

    make_valid_config(&cfg);
    cfg.ssh.keepalive_sec = 301;
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_KEEPALIVE,
                 "keepalive 301");

    make_valid_config(&cfg);
    cfg.ssh.connect_timeout_sec = 4;
    expect_error(config_validate(&cfg, reason, sizeof(reason)),
                 CFG_ERR_CONNECT_TIMEOUT, "timeout 4 s");

    /* Serial */
    make_valid_config(&cfg);
    cfg.serial.baud = 1234;
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_BAUD,
                 "baud 1234");

    make_valid_config(&cfg);
    cfg.serial.data_bits = 9;
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_DATA_BITS,
                 "9 data bits");

    make_valid_config(&cfg);
    cfg.serial.stop_bits = 3;
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_STOP_BITS,
                 "3 stop bits");

    make_valid_config(&cfg);
    cfg.serial.flow_control = CFG_FLOW_RTSCTS;
    expect_error(config_validate(&cfg, reason, sizeof(reason)),
                 CFG_ERR_FLOW_CONTROL, "RTS/CTS is not supported yet");

    make_valid_config(&cfg);
    cfg.serial.columns = 100;
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_COLUMNS,
                 "100 columns");

    make_valid_config(&cfg);
    cfg.serial.rows = 25;
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_ROWS,
                 "25 rows");

    /* System */
    make_valid_config(&cfg);
    cfg.system.device_name[0] = '\0';
    expect_error(config_validate(&cfg, reason, sizeof(reason)),
                 CFG_ERR_DEVICE_NAME, "empty device name");

    make_valid_config(&cfg);
    cfg.system.menu_timeout_sec = 30;
    expect_error(config_validate(&cfg, reason, sizeof(reason)),
                 CFG_ERR_MENU_TIMEOUT, "menu timeout 30 s");

    make_valid_config(&cfg);
    cfg.system.log_level = (cfg_log_t)9;
    expect_error(config_validate(&cfg, reason, sizeof(reason)), CFG_ERR_LOG_LEVEL,
                 "unknown log level");

    end_group("P2-T03", before);
}

static void test_corruption(void)
{
    int before = s_failures;
    begin_group("P2-T04 CRC and truncation");

    app_config_t cfg;
    make_full_config(&cfg);

    uint8_t blob[CONFIG_PACK_MAX];
    size_t len = config_pack(&cfg, blob, sizeof(blob));
    check(len > 0, "payload packed");

    uint32_t crc = config_crc32(blob, len);
    blob[len / 2] ^= 0x5A;
    check(config_crc32(blob, len) != crc, "flipping a byte changes the CRC");
    blob[len / 2] ^= 0x5A;
    check(config_crc32(blob, len) == crc, "restoring the byte restores the CRC");

    app_config_t restored;
    expect_error(config_unpack(&restored, blob, len - 1, CONFIG_SCHEMA_VERSION),
                 CFG_ERR_CORRUPT, "truncated current-version payload");
    expect_error(config_unpack(&restored, blob, len, CONFIG_SCHEMA_VERSION + 1),
                 CFG_ERR_VERSION, "payload from a newer firmware");
    expect_error(config_unpack(&restored, NULL, 0, CONFIG_SCHEMA_VERSION),
                 CFG_ERR_CORRUPT, "empty payload");

    end_group("P2-T04", before);
}

static void test_redaction(void)
{
    int before = s_failures;
    begin_group("P2-T07 secrets never appear in output");

    app_config_t cfg;
    make_full_config(&cfg);
    snprintf(cfg.wifi.password, sizeof(cfg.wifi.password), "WIFI-SECRET-99");
    snprintf(cfg.ssh.password, sizeof(cfg.ssh.password), "SSH-SECRET-77");

    char summary[512];
    config_describe(&cfg, summary, sizeof(summary));

    check(strstr(summary, "WIFI-SECRET-99") == NULL, "Wi-Fi password not logged");
    check(strstr(summary, "SSH-SECRET-77") == NULL, "SSH password not logged");
    check(strstr(summary, "lab-net-5g") != NULL, "SSID is shown");
    check(strstr(summary, "console@server.example.org") != NULL,
          "ssh target is shown");

    char masked[32];
    config_redact("WIFI-SECRET-99", masked, sizeof(masked));
    check(strcmp(masked, "********") == 0, "secrets are masked");
    check(strstr(masked, "SECRET") == NULL, "mask leaks nothing");

    config_redact("", masked, sizeof(masked));
    check(masked[0] == '\0', "empty secret stays empty");

    end_group("P2-T07", before);
}

/* Build a schema-0 payload: only the Wi-Fi block, then the buffer ends. */
static size_t build_v0_payload(uint8_t *out, size_t cap)
{
    size_t pos = 0;
    out[pos++] = 0; /* schema 0 */

    const char *ssid = "legacy-net";
    out[pos++] = (uint8_t)strlen(ssid);
    memcpy(out + pos, ssid, strlen(ssid));
    pos += strlen(ssid);

    out[pos++] = 0;      /* empty Wi-Fi password */
    out[pos++] = 1;      /* auto reconnect */
    out[pos++] = 1;      /* dhcp */
    out[pos++] = 0;      /* ip */
    out[pos++] = 0;      /* netmask */
    out[pos++] = 0;      /* gateway */
    out[pos++] = 0;      /* dns */

    const char *host = "old-host";
    out[pos++] = (uint8_t)strlen(host);
    memcpy(out + pos, host, strlen(host));
    pos += strlen(host);

    out[pos++] = 0;      /* power_save */

    return (pos <= cap) ? pos : 0;
}

static void test_migration(void)
{
    int before = s_failures;
    begin_group("P2-T08 schema migration");

    uint8_t blob[CONFIG_PACK_MAX];
    size_t len = build_v0_payload(blob, sizeof(blob));
    check(len > 0, "v0 payload built");

    app_config_t cfg;
    cfg_err_t err = config_unpack(&cfg, blob, len, 0);
    expect_error(err, CFG_OK, "v0 payload is accepted");
    check(strcmp(cfg.wifi.ssid, "legacy-net") == 0, "v0 wifi ssid migrated");
    check(strcmp(cfg.wifi.hostname, "old-host") == 0, "v0 hostname migrated");
    check(cfg.ssh.keepalive_sec == 30, "new ssh field takes the default");
    check(cfg.serial.baud == 9600, "new serial field takes the default");
    check(cfg.system.menu_timeout_sec == 600, "new system field takes default");
    check(cfg.system.config_version == CONFIG_SCHEMA_VERSION,
          "config version is upgraded");

    end_group("P2-T08", before);
}

/* -------------------------------------------------------------------------- */
/* Device-side tests (NVS store)                                              */
/* -------------------------------------------------------------------------- */

#if defined(ESP_PLATFORM)

#define NS_CONFIG "espserialssh"

static void nvs_corrupt_key(const char *key)
{
    nvs_handle_t handle;
    if (nvs_open(NS_CONFIG, NVS_READWRITE, &handle) != ESP_OK) {
        return;
    }
    const uint8_t junk[5] = { 0xDE, 0xAD, 0xBE, 0xEF, 0x00 };
    nvs_set_blob(handle, key, junk, sizeof(junk));
    nvs_commit(handle);
    nvs_close(handle);
}

/* Flip one byte inside the payload of a stored slot, keeping the header and the
 * length intact. That is what an aborted write or a bit flip looks like: the
 * header still parses but the CRC no longer matches. */
static void nvs_flip_payload_byte(const char *key, size_t payload_offset)
{
    nvs_handle_t handle;
    if (nvs_open(NS_CONFIG, NVS_READWRITE, &handle) != ESP_OK) {
        return;
    }

    size_t len = 0;
    if (nvs_get_blob(handle, key, NULL, &len) == ESP_OK && len > payload_offset) {
        uint8_t *blob = malloc(len);
        if (blob != NULL && nvs_get_blob(handle, key, blob, &len) == ESP_OK) {
            blob[payload_offset] ^= 0xFF;
            nvs_set_blob(handle, key, blob, len);
            nvs_commit(handle);
        }
        free(blob);
    }
    nvs_close(handle);
}

static void test_store_empty(void)
{
    int before = s_failures;
    begin_group("store: empty NVS returns defaults");

    config_store_factory_reset();

    app_config_t cfg;
    bool configured = true;
    uint32_t seq = 99;
    esp_err_t err = config_store_load(&cfg, &configured, &seq);

    check(err == ESP_ERR_NOT_FOUND, "empty NVS reports NOT_FOUND");
    check(!configured, "empty NVS reports 'not configured'");
    check(seq == 0, "empty NVS reports seq 0");
    check(cfg.serial.baud == 9600 && strcmp(cfg.system.device_name,
                                            "ESPSerialSSH") == 0,
          "defaults are returned");

    end_group("store-empty", before);
}

static void test_store_roundtrip(void)
{
    int before = s_failures;
    begin_group("store: save/load round trip and dual slot");

    app_config_t cfg;
    make_valid_config(&cfg);
    snprintf(cfg.wifi.ssid, sizeof(cfg.wifi.ssid), "slot-a-net");
    cfg.ssh.keepalive_sec = 41;

    check(config_store_save(&cfg) == ESP_OK, "first save succeeds");

    app_config_t loaded;
    bool configured = false;
    uint32_t seq_a = 0;
    check(config_store_load(&loaded, &configured, &seq_a) == ESP_OK,
          "first load succeeds");
    check(configured, "loaded config is configured");
    check(strcmp(loaded.wifi.ssid, "slot-a-net") == 0, "ssid restored");
    check(loaded.ssh.keepalive_sec == 41, "keepalive restored");
    check(seq_a == 1, "first save uses seq 1");

    snprintf(cfg.wifi.ssid, sizeof(cfg.wifi.ssid), "slot-b-net");
    cfg.ssh.keepalive_sec = 42;
    check(config_store_save(&cfg) == ESP_OK, "second save succeeds");

    uint32_t seq_b = 0;
    check(config_store_load(&loaded, &configured, &seq_b) == ESP_OK,
          "second load succeeds");
    check(strcmp(loaded.wifi.ssid, "slot-b-net") == 0, "newest value wins");
    check(seq_b == seq_a + 1, "sequence increases by one");

    bool a_valid = false;
    bool b_valid = false;
    uint32_t a_seq = 0;
    uint32_t b_seq = 0;
    check(config_store_slot_status(&a_valid, &a_seq, &b_valid, &b_seq) == ESP_OK,
          "slot status readable");
    check(a_valid && b_valid, "both slots hold a valid blob");
    check(a_seq != b_seq, "slots carry different sequence numbers");

    end_group("store-roundtrip", before);
}

static void test_store_recovery(void)
{
    int before = s_failures;
    begin_group("store: damaged newest slot falls back to the previous one");

    bool a_valid = false;
    bool b_valid = false;
    uint32_t a_seq = 0;
    uint32_t b_seq = 0;
    config_store_slot_status(&a_valid, &a_seq, &b_valid, &b_seq);
    check(a_valid && b_valid, "two valid slots before the damage");

    const char *victim = (a_seq > b_seq) ? "cfg_a" : "cfg_b";
    nvs_corrupt_key(victim);
    printf("[config-test] corrupting %s\n", victim);

    app_config_t loaded;
    bool configured = false;
    uint32_t seq = 0;
    esp_err_t err = config_store_load(&loaded, &configured, &seq);

    check(err == ESP_OK, "load still succeeds");
    check(seq == 1, "recovered from the older slot (seq 1)");
    check(strcmp(loaded.wifi.ssid, "slot-a-net") == 0,
          "falls back to the previous configuration");
    check(loaded.ssh.keepalive_sec == 41, "previous value restored");

    end_group("store-recovery", before);
}

/* Two tasks hammer save() at the same time (P2-T09). */
static volatile int s_writers_done;

static void writer_task(void *arg)
{
    const char *name = (const char *)arg;
    app_config_t cfg;
    make_valid_config(&cfg);
    snprintf(cfg.wifi.ssid, sizeof(cfg.wifi.ssid), "concat-net");

    for (int i = 0; i < 40; i++) {
        if (strcmp(name, "A") == 0) {
            snprintf(cfg.system.device_name, sizeof(cfg.system.device_name), "concA");
            cfg.ssh.keepalive_sec = (uint16_t)(100 + i);
        } else {
            snprintf(cfg.system.device_name, sizeof(cfg.system.device_name), "concB");
            cfg.ssh.keepalive_sec = (uint16_t)(200 + i);
        }
        config_store_save(&cfg);
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    s_writers_done++;
    vTaskDelete(NULL);
}

static void test_store_concurrency(void)
{
    int before = s_failures;
    begin_group("store: concurrent writers do not tear the config");

    s_writers_done = 0;
    xTaskCreate(writer_task, "cfg_a", 4096, "A", 4, NULL);
    xTaskCreate(writer_task, "cfg_b", 4096, "B", 4, NULL);

    for (int waited = 0; waited < 100 && s_writers_done < 2; waited++) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    check(s_writers_done == 2, "both writers finished");

    app_config_t loaded;
    bool configured = false;
    uint32_t seq = 0;
    esp_err_t err = config_store_load(&loaded, &configured, &seq);

    check(err == ESP_OK, "config loads after concurrent writes");
    check(configured, "config still valid");
    check(strcmp(loaded.wifi.ssid, "concat-net") == 0, "ssid intact");

    bool pair_ok =
        (strcmp(loaded.system.device_name, "concA") == 0 &&
         loaded.ssh.keepalive_sec >= 100 && loaded.ssh.keepalive_sec < 200) ||
        (strcmp(loaded.system.device_name, "concB") == 0 &&
         loaded.ssh.keepalive_sec >= 200 && loaded.ssh.keepalive_sec < 300);
    check(pair_ok, "device name and keepalive come from the same write");

    end_group("store-concurrency", before);
}

static void test_store_power_loss(void)
{
    int before = s_failures;
    begin_group("store: aborted write keeps the previous config (P2-T05)");

    /* Heal the slot damaged by the previous test, then write a new value. */
    app_config_t cfg;
    make_valid_config(&cfg);
    snprintf(cfg.wifi.ssid, sizeof(cfg.wifi.ssid), "power-loss-net");
    cfg.ssh.keepalive_sec = 43;
    check(config_store_save(&cfg) == ESP_OK, "save after healing the slot");

    app_config_t loaded;
    bool configured = false;
    uint32_t seq = 0;
    check(config_store_load(&loaded, &configured, &seq) == ESP_OK,
          "newest value loads");
    check(strcmp(loaded.wifi.ssid, "power-loss-net") == 0, "newest ssid present");

    bool a_valid = false;
    bool b_valid = false;
    uint32_t a_seq = 0;
    uint32_t b_seq = 0;
    config_store_slot_status(&a_valid, &a_seq, &b_valid, &b_seq);
    const char *newest = (a_seq > b_seq) ? "cfg_a" : "cfg_b";

    /* Simulate an interrupted write: valid header, damaged payload. */
    nvs_flip_payload_byte(newest, 40);
    printf("[config-test] flipped one payload byte in %s\n", newest);

    check(config_store_load(&loaded, &configured, &seq) == ESP_OK,
          "load survives a damaged newest slot");
    check(strcmp(loaded.wifi.ssid, "slot-a-net") == 0,
          "previous configuration is used");
    check(loaded.ssh.keepalive_sec == 41, "previous values are intact");

    /* And the store heals itself on the next save. */
    check(config_store_save(&cfg) == ESP_OK, "save repairs the damaged slot");
    check(config_store_load(&loaded, &configured, &seq) == ESP_OK,
          "load after repair succeeds");
    check(strcmp(loaded.wifi.ssid, "power-loss-net") == 0, "repaired value wins");

    end_group("store-power-loss", before);
}

static void test_store_nvs_full(void)
{
    int before = s_failures;
    begin_group("store: NVS full reports an error without crashing (P2-T10)");

    nvs_handle_t handle;
    if (nvs_open("fill", NVS_READWRITE, &handle) != ESP_OK) {
        check(false, "fill namespace opens");
        end_group("store-nvs-full", before);
        return;
    }

    /* NVS reuses deleted entries, so a single big-chunk fill leaves room for
     * small writes. Climb down the sizes until even 16 bytes do not fit. */
    static const size_t sizes[] = { 1024, 512, 256, 128, 64, 32, 16 };
    const size_t size_count = sizeof(sizes) / sizeof(sizes[0]);

    uint8_t chunk[1024];
    memset(chunk, 0xA5, sizeof(chunk));
    char key[20];
    unsigned keys = 0;
    size_t total = 0;
    esp_err_t last_err = ESP_OK;

    for (size_t s = 0; s < size_count; s++) {
        for (;;) {
            if (keys >= 6000) {
                break;
            }
            snprintf(key, sizeof(key), "k%u", keys++);
            esp_err_t err = nvs_set_blob(handle, key, chunk, sizes[s]);
            if (err != ESP_OK) {
                last_err = err;
                break;
            }
            total += sizes[s];
        }
        nvs_commit(handle);
    }
    nvs_close(handle);

    printf("[config-test] NVS filled with %u keys / %u bytes, last error %s\n",
           keys, (unsigned)total, esp_err_to_name(last_err));
    check(last_err == ESP_ERR_NVS_NOT_ENOUGH_SPACE ||
          last_err == ESP_ERR_NVS_PAGE_FULL,
          "NVS really ran out of space");

    app_config_t cfg;
    make_valid_config(&cfg);
    snprintf(cfg.wifi.ssid, sizeof(cfg.wifi.ssid), "no-room-net");

    /* Remember whatever is stored right now; that value must survive. */
    app_config_t before_cfg;
    bool configured = false;
    uint32_t seq_before = 0;
    esp_err_t load_err = config_store_load(&before_cfg, &configured, &seq_before);
    check(load_err == ESP_OK, "config loads before the test");

    esp_err_t err = config_store_save(&cfg);
    check(err != ESP_OK, "save reports an error instead of crashing");

    app_config_t loaded;
    uint32_t seq = 0;
    check(config_store_load(&loaded, &configured, &seq) == ESP_OK,
          "the previous configuration still loads");
    check(strcmp(loaded.wifi.ssid, before_cfg.wifi.ssid) == 0 &&
          loaded.ssh.keepalive_sec == before_cfg.ssh.keepalive_sec,
          "previous value is not lost");

    /* Free the space again and make sure saving recovers. */
    if (nvs_open("fill", NVS_READWRITE, &handle) == ESP_OK) {
        nvs_erase_all(handle);
        nvs_commit(handle);
        nvs_close(handle);
    }
    check(config_store_save(&cfg) == ESP_OK, "save works after freeing space");

    end_group("store-nvs-full", before);
}

static void test_store_factory_reset(void)
{
    int before = s_failures;
    begin_group("store: factory reset clears everything");

    check(config_store_factory_reset() == ESP_OK, "reset succeeds");

    app_config_t loaded;
    bool configured = true;
    uint32_t seq = 99;
    esp_err_t err = config_store_load(&loaded, &configured, &seq);

    check(err == ESP_ERR_NOT_FOUND, "reset leaves NVS empty");
    check(!configured, "reset clears the configured flag");
    check(seq == 0, "reset clears the sequence");

    end_group("store-reset", before);
}

#endif /* ESP_PLATFORM */

int config_test_run(void)
{
    s_checks = 0;
    s_failures = 0;

    printf("[config-test] starting (schema %d)\n", CONFIG_SCHEMA_VERSION);

    test_defaults();
    test_roundtrip();
    test_validation();
    test_corruption();
    test_redaction();
    test_migration();

#if defined(ESP_PLATFORM)
    test_store_empty();
    test_store_roundtrip();
    test_store_recovery();
    test_store_power_loss();
    test_store_concurrency();
    test_store_nvs_full();
    test_store_factory_reset();
#endif

    printf("[config-test] %d checks, %d failure(s): %s\n",
           s_checks, s_failures, s_failures == 0 ? "ALL PASS" : "FAILED");
    return s_failures;
}