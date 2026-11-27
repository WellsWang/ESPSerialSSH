#include "ssh_selftest.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "sdkconfig.h"
#include "ssh_client.h"
#include "wifi_manager.h"

#define TAG "ssh_test"

static int s_failures;

static void expect(const char *label, ssh_err_t actual, ssh_err_t expected,
                   const ssh_result_t *result)
{
    bool ok = actual == expected;
    if (!ok) {
        s_failures++;
    }
    ESP_LOGI(TAG, "%s: %s (got %s)", label, ok ? "PASS" : "FAIL",
             ssh_err_text(actual));
    if (result != NULL && result->message[0] != '\0' && !ok) {
        ESP_LOGI(TAG, "    detail: %s", result->message);
    }
}

static void ssh_selftest_task(void *arg)
{
    const app_config_t *cfg = (const app_config_t *)arg;
    ssh_result_t result;
    char output[512];
    size_t out_len = 0;

    if (cfg->ssh.host[0] == '\0' || cfg->ssh.username[0] == '\0') {
        ESP_LOGE(TAG, "SSH host/user are not configured, skipping");
        vTaskDelete(NULL);
        return;
    }

    wifi_status_t wifi;
    memset(&wifi, 0, sizeof(wifi));
    for (int i = 0; i < 60; i++) {
        wifi_manager_get_status(&wifi);
        if (wifi.state == WIFI_STATE_CONNECTED) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    if (wifi.state != WIFI_STATE_CONNECTED) {
        ESP_LOGE(TAG, "Wi-Fi is not connected, skipping the SSH self-test");
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "Wi-Fi ready (ip %s), starting the SSH self-test", wifi.ip);

    /* T01/T02/T03/T05/T07: connect, verify, authenticate, run uptime. */
    ssh_err_t err = ssh_client_test(cfg, &result, output, sizeof(output), &out_len);
    expect("connect + auth + uptime", err, SSH_OK, &result);
    if (err == SSH_OK) {
        ESP_LOGI(TAG, "  algorithms: %s", result.algorithms);
        ESP_LOGI(TAG, "  host key: %s %s%s", result.host_key.key_type,
                 result.host_key.fingerprint,
                 result.host_key.newly_stored ? " (newly stored)" : "");
        ESP_LOGI(TAG, "  handshake+auth: %u ms", (unsigned)result.elapsed_ms);
        ESP_LOGI(TAG, "  uptime output: %s", output);
    }

    /* T06: wrong password must fail with an authentication error. */
    if (cfg->ssh.password[0] != '\0') {
        app_config_t bad = *cfg;
        bad.ssh.password[0] = (bad.ssh.password[0] == 'x') ? 'y' : 'x';
        err = ssh_client_test(&bad, &result, output, sizeof(output), &out_len);
        expect("wrong password", err, SSH_ERR_AUTH, &result);
    }

    /* T08: unresolvable host. */
    app_config_t dns = *cfg;
    snprintf(dns.ssh.host, sizeof(dns.ssh.host), "no-such-host.invalid");
    err = ssh_client_test(&dns, &result, output, sizeof(output), &out_len);
    expect("unknown host name", err, SSH_ERR_DNS, &result);

    /* T09: unreachable address must fail within the timeout. */
    app_config_t slow = *cfg;
    snprintf(slow.ssh.host, sizeof(slow.ssh.host), "192.0.2.1");
    int64_t started = esp_timer_get_time();
    err = ssh_client_test(&slow, &result, output, sizeof(output), &out_len);
    uint32_t took_ms = (uint32_t)((esp_timer_get_time() - started) / 1000);
    bool timeout_ok = (err == SSH_ERR_TIMEOUT || err == SSH_ERR_TCP) &&
                      took_ms <= 20000;
    if (!timeout_ok) {
        s_failures++;
    }
    ESP_LOGI(TAG, "unreachable host: %s (%s after %u ms)",
             timeout_ok ? "PASS" : "FAIL", ssh_err_text(err),
             (unsigned)took_ms);

    /* T04: a changed host key must block the connection. */
    nvs_handle_t handle;
    if (nvs_open(SSH_HOSTKEY_NS, NVS_READWRITE, &handle) == ESP_OK) {
        char bogus[SSH_HOSTKEY_MAX];
        snprintf(bogus, sizeof(bogus),
                 "%.120s:%u|ssh-ed25519|SHA256:AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",
                 cfg->ssh.host, (unsigned)cfg->ssh.port);
        nvs_set_str(handle, SSH_HOSTKEY_KEY, bogus);
        nvs_commit(handle);
        nvs_close(handle);
        ESP_LOGI(TAG, "stored host key replaced with a bogus fingerprint");
    }
    err = ssh_client_test(cfg, &result, output, sizeof(output), &out_len);
    expect("changed host key", err, SSH_ERR_HOST_KEY_MISMATCH, &result);

    /* TOFU recovers after the stored key is erased. */
    ssh_client_forget_hostkey();
    err = ssh_client_test(cfg, &result, output, sizeof(output), &out_len);
    expect("TOFU stores the key again", err, SSH_OK, &result);
    if (err == SSH_OK && result.host_key.newly_stored) {
        ESP_LOGI(TAG, "  host key stored again: %s", result.host_key.fingerprint);
    }

    /* T15: repeated connect/exec/disconnect cycles. */
    uint32_t heap_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    int cycles = CONFIG_ESPSERIALSSH_SSH_SELFTEST_CYCLES;
    int cycle_failures = 0;

    for (int i = 1; i <= cycles; i++) {
        err = ssh_client_test(cfg, &result, output, sizeof(output), &out_len);
        if (err != SSH_OK) {
            cycle_failures++;
            ESP_LOGW(TAG, "cycle %d: %s", i, ssh_err_text(err));
        }
        if (i % 10 == 0) {
            ESP_LOGI(TAG, "cycle %d/%d, internal heap %u KB", i, cycles,
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
        }
    }

    uint32_t heap_after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    int delta = (int)heap_before - (int)heap_after;
    ESP_LOGI(TAG, "%d connect cycles: %d failure(s), heap %u -> %u KB (delta %d)",
             cycles, cycle_failures, (unsigned)(heap_before / 1024),
             (unsigned)(heap_after / 1024), delta);

    if (cycle_failures != 0) {
        s_failures++;
    }
    if (delta > 16384) {
        s_failures++;
        ESP_LOGE(TAG, "heap did not return to the baseline");
    }

    ESP_LOGI(TAG, "ssh self-test %s (%d failure(s))",
             s_failures == 0 ? "PASSED" : "FAILED", s_failures);
    vTaskDelete(NULL);
}

void ssh_selftest_start(const app_config_t *cfg)
{
    s_failures = 0;
    if (xTaskCreate(ssh_selftest_task, "ssh_test", 8192, (void *)cfg, 5, NULL) !=
        pdPASS) {
        ESP_LOGE(TAG, "cannot start the SSH self-test task");
    }
}