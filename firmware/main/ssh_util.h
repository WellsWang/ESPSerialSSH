/*
 * SSH helpers with no ESP-IDF dependency: error text, base64, SHA256 fingerprint
 * formatting and the TOFU host-key decision. Unit tested in ssh_test.c.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SSH_OK = 0,
    SSH_ERR_NOT_CONFIGURED,
    SSH_ERR_DNS,
    SSH_ERR_TCP,
    SSH_ERR_TIMEOUT,
    SSH_ERR_HANDSHAKE,
    SSH_ERR_HOST_KEY_NEW,
    SSH_ERR_HOST_KEY_MISMATCH,
    SSH_ERR_AUTH,
    SSH_ERR_AUTH_METHOD,
    SSH_ERR_SESSION,
    SSH_ERR_CHANNEL,
    SSH_ERR_MEMORY,
    SSH_ERR_IO,
} ssh_err_t;

const char *ssh_err_text(ssh_err_t err);

/* Standard base64 with padding. Returns the output length, 0 on overflow. */
size_t ssh_base64_encode(const uint8_t *data, size_t len, char *out,
                         size_t out_size);

/* "SHA256:<base64>". Returns false on overflow. */
bool ssh_fingerprint_format(const uint8_t *hash, size_t hash_len, char *out,
                            size_t out_size);

typedef enum {
    SSH_HOSTKEY_IGNORE = 0,       /* policy off */
    SSH_HOSTKEY_ACCEPT_NEW,       /* TOFU: nothing stored, save this one */
    SSH_HOSTKEY_ACCEPT_MATCH,
    SSH_HOSTKEY_REJECT_MISMATCH,
    SSH_HOSTKEY_REJECT_UNKNOWN,   /* strict policy and nothing stored */
} ssh_hostkey_decision_t;

/* policy: 0 = strict, 1 = tofu, 2 = off (cfg_hostkey_t). */
ssh_hostkey_decision_t ssh_hostkey_check(int policy, const char *stored,
                                         const char *presented);

/* Unit tests: number of failed checks. */
int ssh_test_run(void);