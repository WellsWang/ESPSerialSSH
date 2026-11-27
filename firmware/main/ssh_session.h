/*
 * Interactive SSH shell session: PTY + shell channel, bidirectional forwarding
 * between UART1 and the SSH channel, with the P5 VT100 adapter in the
 * server-to-terminal direction.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "config.h"
#include "esp_err.h"
#include "ssh_client.h"
#include "ssh_util.h"
#include "vt100.h"

/* Connect, open a channel, request a vt100 PTY (cols x rows) and start a shell.
 * The session is switched to non-blocking afterwards. */
ssh_err_t ssh_session_open(const app_config_t *cfg, ssh_result_t *result);

/*
 * Move data in both directions. Returns the number of bytes forwarded (>= 0) or
 * a negative value when the session ended:
 *   -1 no session, -2 read error, -3 write error, -4 channel closed.
 */
int ssh_session_poll(void);

void ssh_session_close(void);

bool ssh_session_is_open(void);

/* Session counters, for diagnostics. */
void ssh_session_get_counters(uint32_t *rx_from_ssh, uint32_t *tx_to_ssh);

/* VT100 adapter statistics of the current session (UTF-8 replacements,
 * dropped sequences, ...). */
void ssh_session_get_vt100_stats(vt100_stats_t *out);

typedef enum {
    SESSION_STATE_IDLE = 0,   /* no configuration or not started */
    SESSION_STATE_CONNECTING, /* TCP/SSH in progress or waiting to retry */
    SESSION_STATE_READY,      /* shell open */
    SESSION_STATE_ERROR,      /* last attempt failed */
} ssh_session_state_t;

ssh_session_state_t ssh_session_state(void);

const char *ssh_session_state_name(ssh_session_state_t state);

/* While suspended the session keeps running but nothing is written to the
 * terminal; output is buffered (2 KB) and flushed on resume. */
void ssh_session_suspend(bool suspended);

/* Queue bytes for the remote shell (used to refresh the prompt on resume). */
void ssh_session_inject(const void *data, size_t len);

/* Background task: connect with backoff and forward until the session ends. */
void ssh_session_start(const app_config_t *cfg);