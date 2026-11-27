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

/* Background task: connect with backoff and forward until the session ends. */
void ssh_session_start(const app_config_t *cfg);