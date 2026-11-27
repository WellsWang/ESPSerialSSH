#include "wifi_util.h"

#include <string.h>

uint32_t wifi_backoff_delay(int attempt)
{
    static const uint32_t schedule[] = { 5, 10, 30, 60 };
    const int last = (int)(sizeof(schedule) / sizeof(schedule[0])) - 1;

    if (attempt <= 0) {
        return schedule[0];
    }
    if (attempt - 1 > last) {
        return schedule[last];
    }
    return schedule[attempt - 1];
}

bool wifi_reason_is_auth_failure(int reason)
{
    switch (reason) {
    case 2:   /* AUTH_EXPIRE */
    case 15:  /* 4WAY_HANDSHAKE_TIMEOUT */
    case 22:  /* 802_1X_AUTH_FAILED */
    case 23:  /* CIPHER_SUITE_REJECTED */
    case 202: /* AUTH_FAIL */
    case 204: /* HANDSHAKE_TIMEOUT */
        return true;
    default:
        return false;
    }
}

const char *wifi_reason_text(int reason)
{
    switch (reason) {
    case 0:
        return "no error";
    case 2:
    case 202:
        return "authentication rejected";
    case 15:
    case 204:
        return "wrong password or handshake timeout";
    case 22:
    case 23:
        return "security settings rejected";
    case 200:
        return "beacon lost";
    case 201:
        return "access point not found";
    case 203:
        return "association rejected";
    case 205:
        return "connection failed";
    case 8:
        return "access point left";
    default:
        return "disconnected";
    }
}

const char *wifi_auth_name(uint8_t authmode)
{
    switch (authmode) {
    case 0:
        return "open";
    case 1:
        return "wep";
    case 2:
        return "wpa";
    case 3:
        return "wpa2";
    case 4:
        return "wpa/wpa2";
    case 5:
        return "wpa2-ent";
    case 6:
        return "wpa3";
    case 7:
        return "wpa2/wpa3";
    default:
        return "other";
    }
}

int wifi_rssi_bars(int rssi)
{
    if (rssi >= -55) {
        return 4;
    }
    if (rssi >= -65) {
        return 3;
    }
    if (rssi >= -75) {
        return 2;
    }
    if (rssi >= -85) {
        return 1;
    }
    return 0;
}

void wifi_sort_scan(wifi_scan_entry_t *entries, int count)
{
    if (entries == NULL || count < 2) {
        return;
    }

    /* Insertion sort: the list is short and this keeps equal RSSI order. */
    for (int i = 1; i < count; i++) {
        wifi_scan_entry_t key = entries[i];
        int j = i - 1;
        while (j >= 0 && entries[j].rssi < key.rssi) {
            entries[j + 1] = entries[j];
            j--;
        }
        entries[j + 1] = key;
    }
}