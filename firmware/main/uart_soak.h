#pragma once

#include <stddef.h>
#include <stdint.h>

#include "terminal_uart.h"

/*
 * Sustained loopback soak test.
 *
 * For each baud rate in `bauds`, the function streams pseudo-random data on
 * UART1 TX and verifies every byte that comes back on UART1 RX. TX and RX must
 * be connected externally (or the UART must be in internal loopback mode).
 *
 * The function blocks for `bauds_count * seconds` and logs progress every 30 s.
 * It returns nothing; the result is reported through the log.
 */
void uart_soak_run(const terminal_uart_config_t *base_config,
                   const int *bauds,
                   size_t bauds_count,
                   uint32_t seconds);
