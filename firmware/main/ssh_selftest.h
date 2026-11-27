/*
 * P6 integration self-test: runs the whole SSH flow against the configured
 * server and logs pass/fail for each scenario. Enabled with
 * CONFIG_ESPSERIALSSH_SSH_SELFTEST (see sdkconfig.sshtest).
 */

#pragma once

#include "config.h"

void ssh_selftest_start(const app_config_t *cfg);