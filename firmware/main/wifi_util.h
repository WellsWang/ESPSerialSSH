/*
 * Wi-Fi helpers with no ESP-IDF dependency: reconnect schedule, disconnect
 * reason text, auth mode names, RSSI bars and scan result sorting. Keeping them
 * here makes the P4 logic testable on a PC (see wifi_test.c).
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WIFI_SSID_MAX 33

typedef struct {
    char ssid[WIFI_SSID_MAX];
    int8_t rssi;
    uint8_t authmode;
    uint8_t channel;
} wifi_scan_entry_t;

/* 5, 10, 30, 60, 60, ... seconds. `attempt` is 1-based. */
uint32_t wifi_backoff_delay(int attempt);

/* True when the disconnect reason means "do not retry" (bad credentials). */
bool wifi_reason_is_auth_failure(int reason);

/* Human readable text for esp_wifi disconnect reasons (wifi_err_reason_t). */
const char *wifi_reason_text(int reason);

/* Auth mode name: open, wep, wpa, wpa2, wpa3, ... */
const char *wifi_auth_name(uint8_t authmode);

/* 0 (no signal) .. 4 (excellent). */
int wifi_rssi_bars(int rssi);

/* Sort in place, strongest signal first. */
void wifi_sort_scan(wifi_scan_entry_t *entries, int count);

/* Unit tests: number of failed checks. */
int wifi_test_run(void);