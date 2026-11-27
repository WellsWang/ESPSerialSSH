#include "wifi_manager.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"

#define TAG "wifi"

#define SCAN_MAX 16

static app_config_t s_cfg;
static wifi_status_t s_status;
static esp_netif_t *s_netif;
static esp_timer_handle_t s_retry_timer;
static bool s_retry_armed;
static bool s_initialised;

static wifi_scan_entry_t s_scan[SCAN_MAX];
static int s_scan_count = -1; /* -1 = scanning / no results */

const char *wifi_state_name(wifi_state_t state)
{
    switch (state) {
    case WIFI_STATE_IDLE:
        return "idle";
    case WIFI_STATE_CONNECTING:
        return "connecting";
    case WIFI_STATE_CONNECTED:
        return "connected";
    case WIFI_STATE_FAILED:
        return "failed";
    default:
        return "?";
    }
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

static void format_ip4(esp_ip4_addr_t *addr, char *out, size_t cap)
{
    snprintf(out, cap, IPSTR, IP2STR(addr));
}

static void retry_timer_cb(void *arg)
{
    (void)arg;
    s_retry_armed = false;
    if (s_status.state == WIFI_STATE_CONNECTED || s_cfg.wifi.ssid[0] == '\0') {
        return;
    }

    ESP_LOGI(TAG, "reconnect attempt %u", (unsigned)s_status.attempt);
    esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_connect: %s", esp_err_to_name(err));
    }
}

static void schedule_retry(void)
{
    if (s_retry_armed || s_cfg.wifi.ssid[0] == '\0') {
        return;
    }

    s_status.attempt++;
    uint32_t delay_s = wifi_backoff_delay((int)s_status.attempt);
    ESP_LOGW(TAG, "retrying in %u s (attempt %u)", (unsigned)delay_s,
             (unsigned)s_status.attempt);

    esp_err_t err = esp_timer_start_once(s_retry_timer, (uint64_t)delay_s * 1000000ull);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "cannot arm the retry timer: %s", esp_err_to_name(err));
        return;
    }
    s_retry_armed = true;
}

static void update_rssi(void)
{
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        s_status.rssi = ap.rssi;
    }
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;

    if (id == WIFI_EVENT_SCAN_DONE) {
        uint16_t count = 0;
        esp_wifi_scan_get_ap_num(&count);
        if (count > SCAN_MAX) {
            count = SCAN_MAX;
        }

        if (count > 0) {
            wifi_ap_record_t *records = calloc(count, sizeof(*records));
            if (records != NULL) {
                if (esp_wifi_scan_get_ap_records(&count, records) == ESP_OK) {
                    for (int i = 0; i < count; i++) {
                        copy_str(s_scan[i].ssid, sizeof(s_scan[i].ssid),
                                 (const char *)records[i].ssid);
                        s_scan[i].rssi = records[i].rssi;
                        s_scan[i].authmode = records[i].authmode;
                        s_scan[i].channel = records[i].primary;
                    }
                    wifi_sort_scan(s_scan, count);
                    s_scan_count = count;
                    ESP_LOGI(TAG, "scan done: %d network(s), strongest %d dBm", count,
                             count > 0 ? s_scan[0].rssi : 0);
                }
                free(records);
            }
        } else {
            s_scan_count = 0;
            ESP_LOGI(TAG, "scan done: no networks found");
        }
        return;
    }

    if (id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *ev =
            (const wifi_event_sta_disconnected_t *)data;
        int reason = ev != NULL ? ev->reason : 0;

        s_status.state = WIFI_STATE_CONNECTING;
        s_status.rssi = 0;
        copy_str(s_status.last_error, sizeof(s_status.last_error),
                 wifi_reason_text(reason));
        ESP_LOGW(TAG, "disconnected (reason %d: %s)", reason,
                 wifi_reason_text(reason));

        if (wifi_reason_is_auth_failure(reason)) {
            s_status.state = WIFI_STATE_FAILED;
            s_status.attempt = 0;
            ESP_LOGE(TAG, "not retrying: %s", s_status.last_error);
            return;
        }
        schedule_retry();
    }
}

static void on_ip_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;

    const ip_event_got_ip_t *ev = (const ip_event_got_ip_t *)data;
    format_ip4(&ev->ip_info.ip, s_status.ip, sizeof(s_status.ip));
    format_ip4(&ev->ip_info.netmask, s_status.netmask, sizeof(s_status.netmask));
    format_ip4(&ev->ip_info.gw, s_status.gateway, sizeof(s_status.gateway));

    esp_netif_dns_info_t dns;
    s_status.dns[0] = '\0';
    if (esp_netif_get_dns_info(s_netif, ESP_NETIF_DNS_MAIN, &dns) == ESP_OK) {
        format_ip4(&dns.ip.u_addr.ip4, s_status.dns, sizeof(s_status.dns));
    }

    s_status.state = WIFI_STATE_CONNECTED;
    s_status.attempt = 0;
    s_status.last_error[0] = '\0';
    s_status.reconnects++;
    update_rssi();

    wifi_manager_set_power_save(s_cfg.wifi.power_save);

    ESP_LOGI(TAG, "connected to %s, ip %s gw %s dns %s rssi %d",
             s_cfg.wifi.ssid, s_status.ip, s_status.gateway,
             s_status.dns[0] ? s_status.dns : "-", s_status.rssi);
}

esp_err_t wifi_manager_init(void)
{
    if (s_initialised) {
        return ESP_OK;
    }

    ESP_ERROR_CHECK(esp_netif_init());

    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "event loop init: %s", esp_err_to_name(err));
        return err;
    }

    s_netif = esp_netif_create_default_wifi_sta();
    if (s_netif == NULL) {
        return ESP_FAIL;
    }

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                               on_wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                               on_ip_event, NULL));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_start());

    const esp_timer_create_args_t timer_args = {
        .callback = retry_timer_cb,
        .name = "wifi_retry",
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &s_retry_timer));

    memset(&s_status, 0, sizeof(s_status));
    s_status.state = WIFI_STATE_IDLE;
    wifi_manager_set_power_save(false);

    s_initialised = true;
    ESP_LOGI(TAG, "station initialised");
    return ESP_OK;
}

static void apply_network_settings(const app_config_t *cfg)
{
    esp_netif_set_hostname(s_netif, cfg->wifi.hostname);

    if (!cfg->wifi.dhcp) {
        esp_netif_dhcpc_stop(s_netif);

        esp_netif_ip_info_t info = { 0 };
        if (esp_netif_str_to_ip4(cfg->wifi.ip, &info.ip) == ESP_OK &&
            esp_netif_str_to_ip4(cfg->wifi.netmask, &info.netmask) == ESP_OK &&
            esp_netif_str_to_ip4(cfg->wifi.gateway, &info.gw) == ESP_OK) {
            esp_err_t err = esp_netif_set_ip_info(s_netif, &info);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "static IP rejected: %s", esp_err_to_name(err));
            } else {
                ESP_LOGI(TAG, "static IP %s/%s gw %s", cfg->wifi.ip,
                         cfg->wifi.netmask, cfg->wifi.gateway);
            }
        } else {
            ESP_LOGE(TAG, "static IP strings are invalid, keeping DHCP");
            esp_netif_dhcpc_start(s_netif);
        }

        if (cfg->wifi.dns[0] != '\0') {
            esp_netif_dns_info_t dns = { 0 };
            if (esp_netif_str_to_ip4(cfg->wifi.dns, &dns.ip.u_addr.ip4) == ESP_OK) {
                dns.ip.type = ESP_IPADDR_TYPE_V4;
                esp_netif_set_dns_info(s_netif, ESP_NETIF_DNS_MAIN, &dns);
            }
        }
    } else {
        esp_netif_dhcpc_start(s_netif);
    }
}

esp_err_t wifi_manager_apply(const app_config_t *cfg)
{
    if (!s_initialised) {
        return ESP_ERR_INVALID_STATE;
    }

    s_cfg = *cfg;
    s_status.configured = cfg->wifi.ssid[0] != '\0';
    copy_str(s_status.ssid, sizeof(s_status.ssid), cfg->wifi.ssid);

    if (s_retry_armed) {
        esp_timer_stop(s_retry_timer);
        s_retry_armed = false;
    }

    apply_network_settings(cfg);

    wifi_config_t wc = { 0 };
    copy_str((char *)wc.sta.ssid, sizeof(wc.sta.ssid), cfg->wifi.ssid);
    copy_str((char *)wc.sta.password, sizeof(wc.sta.password), cfg->wifi.password);
    wc.sta.threshold.authmode = WIFI_AUTH_OPEN; /* allow open networks too */
    wc.sta.pmf_cfg.capable = true;

    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set_config: %s", esp_err_to_name(err));
        return err;
    }

    s_status.attempt = 0;
    s_status.last_error[0] = '\0';
    s_status.ip[0] = '\0';
    s_status.gateway[0] = '\0';
    s_status.dns[0] = '\0';
    s_status.rssi = 0;

    if (!s_status.configured) {
        esp_wifi_disconnect();
        s_status.state = WIFI_STATE_IDLE;
        ESP_LOGI(TAG, "no SSID configured, station idle");
        return ESP_OK;
    }

    s_status.state = WIFI_STATE_CONNECTING;
    wifi_manager_set_power_save(cfg->wifi.power_save);

    ESP_LOGI(TAG, "connecting to \"%s\" (%s, %s)", cfg->wifi.ssid,
             cfg->wifi.dhcp ? "dhcp" : "static",
             cfg->wifi.password[0] ? "secured" : "open");

    esp_wifi_disconnect();
    err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_connect: %s", esp_err_to_name(err));
        schedule_retry();
    }
    return ESP_OK;
}

void wifi_manager_scan_start(void)
{
    if (!s_initialised) {
        return;
    }

    s_scan_count = -1;

    wifi_scan_config_t scan = { 0 };
    scan.show_hidden = true;
    esp_err_t err = esp_wifi_scan_start(&scan, false);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "scan_start: %s", esp_err_to_name(err));
        s_scan_count = 0;
    }
}

int wifi_manager_scan_get(wifi_scan_entry_t *out, int max)
{
    if (s_scan_count < 0) {
        return -1;
    }
    int count = s_scan_count < max ? s_scan_count : max;
    if (out != NULL && count > 0) {
        memcpy(out, s_scan, (size_t)count * sizeof(*out));
    }
    return s_scan_count;
}

void wifi_manager_get_status(wifi_status_t *out)
{
    if (out == NULL) {
        return;
    }

    if (s_status.state == WIFI_STATE_CONNECTED) {
        update_rssi();
    }
    *out = s_status;
}

void wifi_manager_set_power_save(bool enable)
{
    if (!s_initialised) {
        return;
    }
    esp_err_t err = esp_wifi_set_ps(enable ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "set_ps: %s", esp_err_to_name(err));
    }
}

void wifi_manager_disconnect(void)
{
    if (!s_initialised) {
        return;
    }
    if (s_retry_armed) {
        esp_timer_stop(s_retry_timer);
        s_retry_armed = false;
    }
    esp_wifi_disconnect();
    s_status.state = WIFI_STATE_IDLE;
}