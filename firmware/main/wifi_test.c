/*
 * Unit tests for the Wi-Fi helpers (P4 logic that does not need a radio).
 *
 *     cc -o test_wifi main/wifi_util.c main/wifi_test.c -I main
 */

#include "wifi_util.h"

#include <stdio.h>
#include <string.h>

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

static void begin_group(const char *name)
{
    printf("[wifi-test] %s\n", name);
}

static void end_group(const char *id, int failures_before)
{
    printf("[wifi-test] %s: %s\n", id,
           (s_failures - failures_before) == 0 ? "PASS" : "FAIL");
}

static void test_backoff(void)
{
    int before = s_failures;
    begin_group("P4-T06 reconnect backoff 5/10/30/60");

    check(wifi_backoff_delay(0) == 5, "attempt 0 uses 5 s");
    check(wifi_backoff_delay(1) == 5, "attempt 1 uses 5 s");
    check(wifi_backoff_delay(2) == 10, "attempt 2 uses 10 s");
    check(wifi_backoff_delay(3) == 30, "attempt 3 uses 30 s");
    check(wifi_backoff_delay(4) == 60, "attempt 4 uses 60 s");
    check(wifi_backoff_delay(5) == 60, "attempt 5 stays at 60 s");
    check(wifi_backoff_delay(99) == 60, "large attempts stay at 60 s");

    end_group("P4-T06", before);
}

static void test_reasons(void)
{
    int before = s_failures;
    begin_group("P4-T03/T10 disconnect reason mapping");

    check(wifi_reason_is_auth_failure(15), "handshake timeout stops retries");
    check(wifi_reason_is_auth_failure(202), "auth fail stops retries");
    check(wifi_reason_is_auth_failure(204), "handshake fail stops retries");
    check(!wifi_reason_is_auth_failure(201), "AP not found keeps retrying");
    check(!wifi_reason_is_auth_failure(200), "beacon lost keeps retrying");

    check(strstr(wifi_reason_text(15), "password") != NULL,
          "handshake timeout mentions the password");
    check(strstr(wifi_reason_text(201), "not found") != NULL,
          "missing AP is reported as not found");
    check(strstr(wifi_reason_text(202), "authentication") != NULL,
          "auth rejection is reported");
    check(strlen(wifi_reason_text(12345)) > 0, "unknown reasons still have text");

    end_group("P4-T03/T10", before);
}

static void test_auth_names(void)
{
    int before = s_failures;
    begin_group("P4-T01/T08 scan result labels");

    check(strcmp(wifi_auth_name(0), "open") == 0, "auth 0 is open");
    check(strcmp(wifi_auth_name(3), "wpa2") == 0, "auth 3 is wpa2");
    check(strcmp(wifi_auth_name(6), "wpa3") == 0, "auth 6 is wpa3");
    check(strcmp(wifi_auth_name(7), "wpa2/wpa3") == 0, "auth 7 is mixed");
    check(strcmp(wifi_auth_name(200), "other") == 0, "unknown modes are other");

    end_group("P4-T01/T08", before);
}

static void test_rssi_bars(void)
{
    int before = s_failures;
    begin_group("P4-T07 RSSI meter");

    check(wifi_rssi_bars(-40) == 4, "-40 dBm is 4 bars");
    check(wifi_rssi_bars(-55) == 4, "-55 dBm is 4 bars");
    check(wifi_rssi_bars(-56) == 3, "-56 dBm is 3 bars");
    check(wifi_rssi_bars(-70) == 2, "-70 dBm is 2 bars");
    check(wifi_rssi_bars(-84) == 1, "-84 dBm is 1 bar");
    check(wifi_rssi_bars(-90) == 0, "-90 dBm is 0 bars");

    end_group("P4-T07", before);
}

static void test_scan_sort(void)
{
    int before = s_failures;
    begin_group("P4-T01 scan results sorted by signal");

    wifi_scan_entry_t entries[3];
    memset(entries, 0, sizeof(entries));

    snprintf(entries[0].ssid, sizeof(entries[0].ssid), "weak");
    entries[0].rssi = -85;
    snprintf(entries[1].ssid, sizeof(entries[1].ssid), "strong");
    entries[1].rssi = -45;
    snprintf(entries[2].ssid, sizeof(entries[2].ssid), "middle");
    entries[2].rssi = -65;

    wifi_sort_scan(entries, 3);

    check(strcmp(entries[0].ssid, "strong") == 0, "strongest first");
    check(strcmp(entries[1].ssid, "middle") == 0, "then the middle one");
    check(strcmp(entries[2].ssid, "weak") == 0, "weakest last");

    /* Single and empty lists must not be touched. */
    wifi_sort_scan(entries, 1);
    wifi_sort_scan(NULL, 0);
    check(strcmp(entries[0].ssid, "strong") == 0, "single entry unchanged");

    end_group("P4-T01", before);
}

int wifi_test_run(void)
{
    s_checks = 0;
    s_failures = 0;

    printf("[wifi-test] starting\n");

    test_backoff();
    test_reasons();
    test_auth_names();
    test_rssi_bars();
    test_scan_sort();

    printf("[wifi-test] %d checks, %d failure(s): %s\n", s_checks, s_failures,
           s_failures == 0 ? "ALL PASS" : "FAILED");
    return s_failures;
}