/*
 * Persistent configuration storage (NVS, dual slot + sequence + CRC).
 *
 * Two slots are written alternately. Each blob carries a header with a magic,
 * the schema version, a monotonically increasing sequence number and a CRC32 of
 * the payload. On load the newest valid slot wins, so a power loss during a
 * write leaves the previous configuration intact (P2-T05), and a damaged slot
 * silently falls back to the other one (P2-T04).
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "config.h"
#include "esp_err.h"

/* Initialise NVS and the internal mutex. Safe to call once at boot. */
esp_err_t config_store_init(void);

/*
 * Load the newest valid configuration.
 * Returns ESP_OK when a saved configuration was found, ESP_ERR_NOT_FOUND when
 * NVS is empty (defaults are still written to *cfg), ESP_ERR_INVALID_STATE when
 * every stored slot is corrupt, or ESP_ERR_INVALID_VERSION when the data comes
 * from a newer firmware.
 */
esp_err_t config_store_load(app_config_t *cfg, bool *is_configured, uint32_t *seq);

/* Validate and persist. Returns ESP_ERR_INVALID_ARG when validation fails. */
esp_err_t config_store_save(const app_config_t *cfg);

/* Erase both slots and the saved host keys. */
esp_err_t config_store_factory_reset(void);

/* Slot diagnostics: which slot is valid and with which sequence number. */
esp_err_t config_store_slot_status(bool *a_valid, uint32_t *a_seq,
                                   bool *b_valid, uint32_t *b_seq);

/* "a", "b" or "-" for the slot used by the last load/save. */
char config_store_last_slot(void);