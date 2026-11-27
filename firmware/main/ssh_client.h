/*
 * SSH client built on libssh2: TCP connect with timeout, handshake, TOFU host
 * key verification, password (and keyboard-interactive) authentication, command
 * execution and keepalive configuration.
 *
 * The API is synchronous with explicit timeouts; P7 drives it from the session
 * task.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "ssh_util.h"

#define SSH_HOSTKEY_NS   "hostkeys"
#define SSH_HOSTKEY_KEY  "server"
#define SSH_HOSTKEY_MAX  320

typedef struct {
    char key_type[24];
    char fingerprint[96];
    bool newly_stored;
} ssh_host_key_t;

typedef struct {
    ssh_err_t err;
    char message[128];
    char algorithms[192];
    ssh_host_key_t host_key;
    uint32_t elapsed_ms;
} ssh_result_t;

/* One-time libssh2 initialisation. */
void ssh_client_init(void);

/* Connect, handshake, verify the host key and authenticate. */
ssh_err_t ssh_client_open(const app_config_t *cfg, ssh_result_t *result);

/* Run a command on the open session and collect stdout+stderr. */
ssh_err_t ssh_client_exec(const char *command, char *out, size_t out_size,
                          size_t *out_len, int *exit_code);

void ssh_client_close(void);

/* open + exec("uptime") + close, for the menu and the self-test. */
ssh_err_t ssh_client_test(const app_config_t *cfg, ssh_result_t *result,
                          char *output, size_t output_size, size_t *output_len);

/* Erase the stored host key (factory reset also does this). */
void ssh_client_forget_hostkey(void);

/* Handles used by the interactive session layer (P7). */
void *ssh_client_session_handle(void);
int ssh_client_socket_handle(void);
void ssh_client_set_nonblocking(bool enable);

/* Fingerprint of the stored host key, or "" when nothing is stored. */
bool ssh_client_stored_fingerprint(char *out, size_t cap);