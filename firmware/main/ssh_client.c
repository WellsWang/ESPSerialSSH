#include "ssh_client.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "libssh2.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "nvs.h"

#define TAG "ssh"

static int s_sock = -1;
static LIBSSH2_SESSION *s_session;
static LIBSSH2_CHANNEL *s_channel;
static bool s_libssh2_ready;

/* -------------------------------------------------------------------------- */
/* Host key storage (TOFU)                                                    */
/* -------------------------------------------------------------------------- */

static bool hostkey_load(char *out, size_t cap)
{
    nvs_handle_t handle;
    if (nvs_open(SSH_HOSTKEY_NS, NVS_READONLY, &handle) != ESP_OK) {
        out[0] = '\0';
        return false;
    }

    size_t len = cap;
    esp_err_t err = nvs_get_str(handle, SSH_HOSTKEY_KEY, out, &len);
    nvs_close(handle);

    if (err != ESP_OK) {
        out[0] = '\0';
        return false;
    }
    return true;
}

static void hostkey_save(const char *value)
{
    nvs_handle_t handle;
    if (nvs_open(SSH_HOSTKEY_NS, NVS_READWRITE, &handle) != ESP_OK) {
        return;
    }
    nvs_set_str(handle, SSH_HOSTKEY_KEY, value);
    nvs_commit(handle);
    nvs_close(handle);
}

void ssh_client_forget_hostkey(void)
{
    nvs_handle_t handle;
    if (nvs_open(SSH_HOSTKEY_NS, NVS_READWRITE, &handle) != ESP_OK) {
        return;
    }
    nvs_erase_key(handle, SSH_HOSTKEY_KEY);
    nvs_commit(handle);
    nvs_close(handle);
    ESP_LOGI(TAG, "stored host key erased");
}

void *ssh_client_session_handle(void)
{
    return s_session;
}

int ssh_client_socket_handle(void)
{
    return s_sock;
}

void ssh_client_set_nonblocking(bool enable)
{
    if (s_session != NULL) {
        libssh2_session_set_blocking(s_session, enable ? 0 : 1);
    }
}

bool ssh_client_stored_fingerprint(char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return false;
    }
    out[0] = '\0';

    char stored[SSH_HOSTKEY_MAX];
    if (!hostkey_load(stored, sizeof(stored))) {
        return false;
    }

    /* Format: host:port|type|fingerprint */
    const char *first = strchr(stored, '|');
    if (first == NULL) {
        return false;
    }
    const char *second = strchr(first + 1, '|');
    if (second == NULL) {
        return false;
    }
    snprintf(out, cap, "%s", second + 1);
    return out[0] != '\0';
}

/* -------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* -------------------------------------------------------------------------- */

static void set_error(ssh_result_t *result, ssh_err_t err, const char *detail)
{
    result->err = err;
    if (detail != NULL && detail[0] != '\0') {
        snprintf(result->message, sizeof(result->message), "%s: %.70s",
                 ssh_err_text(err), detail);
    } else {
        snprintf(result->message, sizeof(result->message), "%s",
                 ssh_err_text(err));
    }
}

static const char *hostkey_type_name(int type)
{
    switch (type) {
    case LIBSSH2_HOSTKEY_TYPE_RSA:
        return "ssh-rsa";
    case LIBSSH2_HOSTKEY_TYPE_DSS:
        return "ssh-dss";
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_256:
        return "ecdsa-sha2-nistp256";
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_384:
        return "ecdsa-sha2-nistp384";
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_521:
        return "ecdsa-sha2-nistp521";
    case LIBSSH2_HOSTKEY_TYPE_ED25519:
        return "ssh-ed25519";
    default:
        return "unknown";
    }
}

static void fill_algorithms(ssh_result_t *result)
{
    const char *kex = libssh2_session_methods(s_session, LIBSSH2_METHOD_KEX);
    const char *crypt =
        libssh2_session_methods(s_session, LIBSSH2_METHOD_CRYPT_CS);
    const char *mac = libssh2_session_methods(s_session, LIBSSH2_METHOD_MAC_CS);
    const char *hostkey =
        libssh2_session_methods(s_session, LIBSSH2_METHOD_HOSTKEY);

    snprintf(result->algorithms, sizeof(result->algorithms),
             "kex=%s crypt=%s mac=%s hostkey=%s", kex ? kex : "?",
             crypt ? crypt : "?", mac ? mac : "?", hostkey ? hostkey : "?");
}

static void close_socket(void)
{
    if (s_sock >= 0) {
        close(s_sock);
        s_sock = -1;
    }
}

static ssh_err_t wait_for_connect(int sock, int timeout_ms)
{
    fd_set write_set;
    FD_ZERO(&write_set);
    FD_SET(sock, &write_set);

    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    int rc = select(sock + 1, NULL, &write_set, NULL, &tv);
    if (rc == 0) {
        return SSH_ERR_TIMEOUT;
    }
    if (rc < 0) {
        return SSH_ERR_TCP;
    }

    int so_error = 0;
    socklen_t len = sizeof(so_error);
    if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &so_error, &len) != 0 ||
        so_error != 0) {
        return SSH_ERR_TCP;
    }
    return SSH_OK;
}

/* -------------------------------------------------------------------------- */
/* Authentication                                                             */
/* -------------------------------------------------------------------------- */

static void kbdint_callback(const char *name, int name_len,
                            const char *instruction, int instruction_len,
                            int num_prompts,
                            const LIBSSH2_USERAUTH_KBDINT_PROMPT *prompts,
                            LIBSSH2_USERAUTH_KBDINT_RESPONSE *responses,
                            void **abstract)
{
    (void)name;
    (void)name_len;
    (void)instruction;
    (void)instruction_len;
    (void)prompts;

    const char *password = (const char *)(*abstract);
    for (int i = 0; i < num_prompts; i++) {
        size_t len = strlen(password);
        responses[i].text = (char *)malloc(len);
        if (responses[i].text != NULL) {
            memcpy(responses[i].text, password, len);
            responses[i].length = (unsigned int)len;
        }
    }
}

static ssh_err_t authenticate(const app_config_t *cfg, ssh_result_t *result)
{
    int rc = libssh2_userauth_password(s_session, cfg->ssh.username,
                                       cfg->ssh.password);
    if (rc == 0) {
        ESP_LOGI(TAG, "password authentication succeeded");
        return SSH_OK;
    }

    ESP_LOGW(TAG, "password auth failed (%d), trying keyboard-interactive", rc);

    /* libssh2 hands the session's abstract pointer to the callback. */
    void **abstract = libssh2_session_abstract(s_session);
    *abstract = (void *)cfg->ssh.password;

    rc = libssh2_userauth_keyboard_interactive(s_session, cfg->ssh.username,
                                               kbdint_callback);

    if (rc == 0) {
        ESP_LOGI(TAG, "keyboard-interactive authentication succeeded");
        return SSH_OK;
    }

    char *msg = NULL;
    int msg_len = 0;
    libssh2_session_last_error(s_session, &msg, &msg_len, 0);
    set_error(result, SSH_ERR_AUTH, msg);
    return SSH_ERR_AUTH;
}

/* -------------------------------------------------------------------------- */
/* Public API                                                                 */
/* -------------------------------------------------------------------------- */

void ssh_client_init(void)
{
    if (s_libssh2_ready) {
        return;
    }
    if (libssh2_init(0) == 0) {
        s_libssh2_ready = true;
        ESP_LOGI(TAG, "libssh2 %s ready", libssh2_version(0));
    } else {
        ESP_LOGE(TAG, "libssh2_init failed");
    }
}

static void close_session(void)
{
    if (s_channel != NULL) {
        libssh2_channel_free(s_channel);
        s_channel = NULL;
    }
    if (s_session != NULL) {
        libssh2_session_disconnect(s_session, "bye");
        libssh2_session_free(s_session);
        s_session = NULL;
    }
    close_socket();
}

void ssh_client_close(void)
{
    close_session();
}

ssh_err_t ssh_client_open(const app_config_t *cfg, ssh_result_t *result)
{
    memset(result, 0, sizeof(*result));
    int64_t started = esp_timer_get_time();

    if (cfg->ssh.host[0] == '\0' || cfg->ssh.username[0] == '\0') {
        set_error(result, SSH_ERR_NOT_CONFIGURED, NULL);
        return result->err;
    }

    ssh_client_init();
    close_session();

    char port[8];
    snprintf(port, sizeof(port), "%u", (unsigned)cfg->ssh.port);

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo *addr = NULL;
    int rc = getaddrinfo(cfg->ssh.host, port, &hints, &addr);
    if (rc != 0 || addr == NULL) {
        set_error(result, SSH_ERR_DNS, cfg->ssh.host);
        return result->err;
    }

    s_sock = socket(AF_INET, SOCK_STREAM, 0);
    if (s_sock < 0) {
        freeaddrinfo(addr);
        set_error(result, SSH_ERR_TCP, "socket()");
        return result->err;
    }

    int flags = fcntl(s_sock, F_GETFL, 0);
    fcntl(s_sock, F_SETFL, flags | O_NONBLOCK);

    int timeout_ms = (int)cfg->ssh.connect_timeout_sec * 1000;
    rc = connect(s_sock, addr->ai_addr, addr->ai_addrlen);
    if (rc != 0 && errno != EINPROGRESS) {
        freeaddrinfo(addr);
        close_socket();
        set_error(result, SSH_ERR_TCP, "connect()");
        return result->err;
    }

    ssh_err_t err = (rc == 0) ? SSH_OK : wait_for_connect(s_sock, timeout_ms);
    freeaddrinfo(addr);
    if (err != SSH_OK) {
        close_socket();
        set_error(result, err, err == SSH_ERR_TIMEOUT ? "TCP connect" : NULL);
        return result->err;
    }

    fcntl(s_sock, F_SETFL, flags);
    struct timeval io_timeout;
    io_timeout.tv_sec = cfg->ssh.connect_timeout_sec;
    io_timeout.tv_usec = 0;
    setsockopt(s_sock, SOL_SOCKET, SO_RCVTIMEO, &io_timeout, sizeof(io_timeout));
    setsockopt(s_sock, SOL_SOCKET, SO_SNDTIMEO, &io_timeout, sizeof(io_timeout));

    ESP_LOGI(TAG, "TCP connected to %s:%u", cfg->ssh.host,
             (unsigned)cfg->ssh.port);

    s_session = libssh2_session_init();
    if (s_session == NULL) {
        close_session();
        set_error(result, SSH_ERR_MEMORY, "session_init");
        return result->err;
    }
    libssh2_session_set_blocking(s_session, 1);
    libssh2_session_set_timeout(s_session, (long)timeout_ms);

    rc = libssh2_session_handshake(s_session, s_sock);
    if (rc != 0) {
        char *msg = NULL;
        int msg_len = 0;
        libssh2_session_last_error(s_session, &msg, &msg_len, 0);
        close_session();
        set_error(result, rc == LIBSSH2_ERROR_TIMEOUT ? SSH_ERR_TIMEOUT
                                                       : SSH_ERR_HANDSHAKE,
                  msg);
        return result->err;
    }

    fill_algorithms(result);
    ESP_LOGI(TAG, "handshake ok: %s", result->algorithms);

    /* Host key */
    size_t key_len = 0;
    int key_type = 0;
    const char *key = libssh2_session_hostkey(s_session, &key_len, &key_type);
    const char *hash =
        libssh2_hostkey_hash(s_session, LIBSSH2_HOSTKEY_HASH_SHA256);
    if (key == NULL || hash == NULL) {
        close_session();
        set_error(result, SSH_ERR_HANDSHAKE, "no host key");
        return result->err;
    }

    snprintf(result->host_key.key_type, sizeof(result->host_key.key_type), "%s",
             hostkey_type_name(key_type));
    ssh_fingerprint_format((const uint8_t *)hash, 32,
                           result->host_key.fingerprint,
                           sizeof(result->host_key.fingerprint));

    char target[96];
    snprintf(target, sizeof(target), "%.80s:%u", cfg->ssh.host,
             (unsigned)cfg->ssh.port);

    char stored[SSH_HOSTKEY_MAX];
    hostkey_load(stored, sizeof(stored));

    const char *stored_fp = "";
    size_t target_len = strlen(target);
    if (stored[0] != '\0' && strncmp(stored, target, target_len) == 0 &&
        stored[target_len] == '|') {
        const char *sep = strchr(stored + target_len + 1, '|');
        if (sep != NULL) {
            stored_fp = sep + 1;
        }
    }

    ssh_hostkey_decision_t decision =
        ssh_hostkey_check((int)cfg->ssh.host_key_policy, stored_fp,
                          result->host_key.fingerprint);

    switch (decision) {
    case SSH_HOSTKEY_IGNORE:
        ESP_LOGW(TAG, "host key policy is off, not verifying");
        break;

    case SSH_HOSTKEY_ACCEPT_NEW: {
        char record[SSH_HOSTKEY_MAX];
        snprintf(record, sizeof(record), "%.120s|%.24s|%.120s", target,
                 result->host_key.key_type, result->host_key.fingerprint);
        hostkey_save(record);
        result->host_key.newly_stored = true;
        ESP_LOGW(TAG, "new host key stored (TOFU): %s",
                 result->host_key.fingerprint);
        break;
    }

    case SSH_HOSTKEY_ACCEPT_MATCH:
        ESP_LOGI(TAG, "host key matches the stored fingerprint");
        break;

    case SSH_HOSTKEY_REJECT_UNKNOWN:
        close_session();
        set_error(result, SSH_ERR_HOST_KEY_NEW, result->host_key.fingerprint);
        return result->err;

    case SSH_HOSTKEY_REJECT_MISMATCH:
    default: {
        char detail[128];
        snprintf(detail, sizeof(detail), "stored %.60s, presented %.60s",
                 stored_fp[0] ? stored_fp : "-", result->host_key.fingerprint);
        close_session();
        set_error(result, SSH_ERR_HOST_KEY_MISMATCH, detail);
        return result->err;
    }
    }

    err = authenticate(cfg, result);
    if (err != SSH_OK) {
        close_session();
        return err;
    }

    if (cfg->ssh.keepalive_sec > 0) {
        libssh2_keepalive_config(s_session, 1, (unsigned)cfg->ssh.keepalive_sec);
    }

    result->err = SSH_OK;
    result->elapsed_ms =
        (uint32_t)((esp_timer_get_time() - started) / 1000);
    ESP_LOGI(TAG, "session ready in %u ms", (unsigned)result->elapsed_ms);
    return SSH_OK;
}

ssh_err_t ssh_client_exec(const char *command, char *out, size_t out_size,
                          size_t *out_len, int *exit_code)
{
    if (out_len != NULL) {
        *out_len = 0;
    }
    if (exit_code != NULL) {
        *exit_code = -1;
    }
    if (s_session == NULL) {
        return SSH_ERR_SESSION;
    }

    s_channel = libssh2_channel_open_session(s_session);
    if (s_channel == NULL) {
        return SSH_ERR_CHANNEL;
    }
    if (libssh2_channel_exec(s_channel, command) != 0) {
        libssh2_channel_free(s_channel);
        s_channel = NULL;
        return SSH_ERR_CHANNEL;
    }

    size_t used = 0;
    char buffer[256];
    int idle_rounds = 0;

    while (idle_rounds < 200) {
        ssize_t n = libssh2_channel_read(s_channel, buffer, sizeof(buffer));
        if (n > 0) {
            idle_rounds = 0;
            if (out != NULL && used + (size_t)n < out_size) {
                memcpy(out + used, buffer, (size_t)n);
            }
            used += (size_t)n;
            continue;
        }
        if (n == LIBSSH2_ERROR_EAGAIN) {
            idle_rounds++;
            continue;
        }
        if (libssh2_channel_eof(s_channel)) {
            break;
        }
        if (n < 0) {
            break;
        }
        /* n == 0 with no EOF: keep draining briefly. */
        idle_rounds++;
    }

    if (out != NULL && out_size > 0) {
        size_t copy = used < out_size - 1 ? used : out_size - 1;
        out[copy] = '\0';
    }
    if (out_len != NULL) {
        *out_len = used;
    }

    libssh2_channel_close(s_channel);
    if (exit_code != NULL) {
        *exit_code = libssh2_channel_get_exit_status(s_channel);
    }
    libssh2_channel_free(s_channel);
    s_channel = NULL;
    return SSH_OK;
}

ssh_err_t ssh_client_test(const app_config_t *cfg, ssh_result_t *result,
                          char *output, size_t output_size, size_t *output_len)
{
    ssh_err_t err = ssh_client_open(cfg, result);
    if (err != SSH_OK) {
        return err;
    }

    size_t len = 0;
    int exit_code = -1;
    ssh_err_t exec_err =
        ssh_client_exec("uptime", output, output_size, &len, &exit_code);
    if (output_len != NULL) {
        *output_len = len;
    }
    if (exec_err != SSH_OK) {
        close_session();
        set_error(result, exec_err, "uptime");
        return exec_err;
    }

    ESP_LOGI(TAG, "uptime exit=%d: %s", exit_code, output != NULL ? output : "");
    close_session();
    return SSH_OK;
}