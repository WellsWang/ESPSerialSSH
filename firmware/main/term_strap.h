/*
 * Terminal profile strap.
 *
 * GPIO with an internal pull-down:
 *   low  / unconnected -> VT100
 *   high / tied to 3V3 -> TeleVideo 910
 *
 * The Kconfig choice can force a profile for bench tests without a jumper.
 */

#pragma once

#include "term_profile.h"

/* Read the strap and return the selected profile. Call once at boot. */
term_profile_id_t term_strap_select(void);

/* Human-readable description for logs and the diagnostics page, for example
 * "TeleVideo 910 (strap high)" or "VT100 (forced)". */
void term_strap_describe(char *out, size_t cap);
