/* Terminal sequence probe (see term_probe.c). Runs forever on the serial
 * port until power is cycled. */
#pragma once

#include "term_profile.h"

void term_probe_run(const term_profile_t *profile);