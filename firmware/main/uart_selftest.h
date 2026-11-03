#pragma once

#include "terminal_uart.h"

/*
 * Run a TTL loopback self-test. The TX and RX GPIOs must be connected with a
 * jumper wire. The function blocks for a few seconds and logs one line per
 * configuration.
 */
void uart_selftest_run(const terminal_uart_config_t *base_config);
