/*
 * Wi-Fi station manager: scan, connect, DHCP/static IP, hostname, reconnect
 * backoff and status. All ESP-IDF specifics live here; the testable helpers are
 * in wifi_util.c.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "config.h"
#include "esp_err.h"
#include "wifi_util.h"

typedef enum {
    WIFI_STATE_IDLE = 0,
    WIFI_STATE_CONNECTING,
    WIFI_STATE_CONNECTED,
    WIFI_STATE_FAILED,
} wifi_state_t;

typedef struct {
    wifi_state_t state;
    bool configured;
    char ssid[WIFI_SSID_MAX];
    char ip[16];
    char netmask[16];
    char gateway[16];
    char dns[16];
    int8_t rssi;
    uint32_t reconnects;
    uint32_t attempt;
    char last_error[64];
} wifi_status_t;

const char *wifi_state_name(wifi_state_t state);

/* Initialise the driver and the default STA netif. Safe to call once. */
esp_err_t wifi_manager_init(void);

/* Apply a configuration: hostname, DHCP/static address, credentials and, when
 * an SSID is present, start connecting (with backoff on failure). */
esp_err_t wifi_manager_apply(const app_config_t *cfg);

/* Asynchronous scan. Results become available through wifi_manager_scan_get(). */
void wifi_manager_scan_start(void);

/* Returns the number of results, or -1 while a scan is still running. */
int wifi_manager_scan_get(wifi_scan_entry_t *out, int max);

void wifi_manager_get_status(wifi_status_t *out);

/* WIFI_PS_NONE when disabled (lower latency), otherwise the default modem sleep. */
void wifi_manager_set_power_save(bool enable);

void wifi_manager_disconnect(void);