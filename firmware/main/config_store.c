#include "config_store.h"

#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "nvs_flash.h"

#define TAG "config_store"

#define NS_CONFIG   "espserialssh"
#define NS_HOSTKEY  "hostkeys"
#define KEY_A       "cfg_a"
#define KEY_B       "cfg_b"

/* Header: magic | schema | seq | payload length | payload CRC32. */
#define CFG_MAGIC   0x46435345u /* "ESCF" little-endian */
#define HDR_SIZE    16

typedef struct {
    bool present;   /* key exists */
    bool valid;     /* header and CRC check out */
    uint32_t seq;
    uint16_t schema;
    uint8_t *payload;
    size_t payload_len;
} slot_t;

static SemaphoreHandle_t s_lock;
static char s_last_slot = '-';

static uint8_t s_blob[HDR_SIZE + CONFIG_PACK_MAX];

/* -------------------------------------------------------------------------- */
/* Header helpers                                                             */
/* -------------------------------------------------------------------------- */

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)(v >> 8);
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static uint16_t get_u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool seq_is_newer(uint32_t candidate, uint32_t reference)
{
    return (int32_t)(candidate - reference) > 0;
}

/* -------------------------------------------------------------------------- */
/* Slot access                                                                */
/* -------------------------------------------------------------------------- */

static void slot_free(slot_t *slot)
{
    free(slot->payload);
    slot->payload = NULL;
    slot->payload_len = 0;
}

static esp_err_t read_slot(nvs_handle_t handle, const char *key, slot_t *out)
{
    memset(out, 0, sizeof(*out));

    size_t len = 0;
    esp_err_t err = nvs_get_blob(handle, key, NULL, &len);
    if (err == ESP_ERR_NVS_NOT_FOUND || len == 0) {
        return ESP_OK; /* absent, not an error */
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "slot %s: cannot read size: %s", key, esp_err_to_name(err));
        return err;
    }

    out->present = true;
    if (len < HDR_SIZE) {
        ESP_LOGW(TAG, "slot %s: blob is %u bytes, shorter than the header",
                 key, (unsigned)len);
        return ESP_OK;
    }

    uint8_t *blob = malloc(len);
    if (blob == NULL) {
        return ESP_ERR_NO_MEM;
    }
    err = nvs_get_blob(handle, key, blob, &len);
    if (err != ESP_OK) {
        free(blob);
        return err;
    }

    uint32_t magic = get_u32(blob);
    uint16_t schema = get_u16(blob + 4);
    uint32_t seq = get_u32(blob + 6);
    uint16_t payload_len = get_u16(blob + 10);
    uint32_t crc = get_u32(blob + 12);

    if (magic != CFG_MAGIC) {
        ESP_LOGW(TAG, "slot %s: bad magic 0x%08x", key, (unsigned)magic);
        free(blob);
        return ESP_OK;
    }
    if ((size_t)payload_len != len - HDR_SIZE) {
        ESP_LOGW(TAG, "slot %s: length mismatch (header %u, blob %u)",
                 key, (unsigned)payload_len, (unsigned)(len - HDR_SIZE));
        free(blob);
        return ESP_OK;
    }
    if (config_crc32(blob + HDR_SIZE, payload_len) != crc) {
        ESP_LOGW(TAG, "slot %s: CRC mismatch", key);
        free(blob);
        return ESP_OK;
    }

    out->payload = malloc(payload_len);
    if (out->payload == NULL) {
        free(blob);
        return ESP_ERR_NO_MEM;
    }
    memcpy(out->payload, blob + HDR_SIZE, payload_len);
    out->payload_len = payload_len;
    out->seq = seq;
    out->schema = schema;
    out->valid = true;
    free(blob);
    return ESP_OK;
}

/* -------------------------------------------------------------------------- */
/* Public API                                                                 */
/* -------------------------------------------------------------------------- */

esp_err_t config_store_init(void)
{
    if (s_lock != NULL) {
        return ESP_OK;
    }

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS needs to be erased (%s)", esp_err_to_name(err));
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_flash_init failed: %s", esp_err_to_name(err));
        return err;
    }

    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "NVS ready (namespace %s, dual slot)", NS_CONFIG);
    return ESP_OK;
}

static void lock(void)
{
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
}

static void unlock(void)
{
    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
}

esp_err_t config_store_load(app_config_t *cfg, bool *is_configured, uint32_t *seq)
{
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t result = ESP_OK;

    lock();

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NS_CONFIG, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        config_set_defaults(cfg);
        if (is_configured != NULL) {
            *is_configured = false;
        }
        if (seq != NULL) {
            *seq = 0;
        }
        s_last_slot = '-';
        ESP_LOGI(TAG, "no stored configuration, using defaults");
        unlock();
        return ESP_ERR_NOT_FOUND;
    }
    if (err != ESP_OK) {
        unlock();
        return err;
    }

    slot_t a;
    slot_t b;
    esp_err_t err_a = read_slot(handle, KEY_A, &a);
    esp_err_t err_b = read_slot(handle, KEY_B, &b);
    nvs_close(handle);

    if (err_a != ESP_OK || err_b != ESP_OK) {
        slot_free(&a);
        slot_free(&b);
        unlock();
        return (err_a != ESP_OK) ? err_a : err_b;
    }

    /* Pick the newest valid slot. */
    slot_t *chosen = NULL;
    const char *chosen_name = "-";
    if (a.valid && b.valid) {
        if (seq_is_newer(b.seq, a.seq)) {
            chosen = &b;
            chosen_name = "b";
        } else {
            chosen = &a;
            chosen_name = "a";
        }
    } else if (a.valid) {
        chosen = &a;
        chosen_name = "a";
    } else if (b.valid) {
        chosen = &b;
        chosen_name = "b";
    }

    /* Report the discarded slot so a damaged write is visible in the log. */
    if (a.present && !a.valid) {
        ESP_LOGW(TAG, "slot a is damaged, ignoring it");
    }
    if (b.present && !b.valid) {
        ESP_LOGW(TAG, "slot b is damaged, ignoring it");
    }

    if (chosen == NULL) {
        config_set_defaults(cfg);
        if (is_configured != NULL) {
            *is_configured = false;
        }
        if (seq != NULL) {
            *seq = 0;
        }
        s_last_slot = '-';

        /* Empty NVS (nothing ever saved) is not an error. Only a present but
         * unusable slot is. */
        bool any_present = a.present || b.present;
        if (any_present) {
            ESP_LOGE(TAG, "no valid slot found, falling back to defaults");
            result = ESP_ERR_INVALID_STATE;
        } else {
            ESP_LOGI(TAG, "no stored configuration, using defaults");
            result = ESP_ERR_NOT_FOUND;
        }

        slot_free(&a);
        slot_free(&b);
        unlock();
        return result;
    }

    cfg_err_t cfg_err = config_unpack(cfg, chosen->payload, chosen->payload_len,
                                      chosen->schema);
    if (cfg_err != CFG_OK) {
        ESP_LOGE(TAG, "slot %s cannot be parsed: %s", chosen_name,
                 config_err_message(cfg_err));
        config_set_defaults(cfg);
        if (is_configured != NULL) {
            *is_configured = false;
        }
        if (seq != NULL) {
            *seq = 0;
        }
        s_last_slot = '-';
        result = (cfg_err == CFG_ERR_VERSION) ? ESP_ERR_INVALID_VERSION
                                              : ESP_ERR_INVALID_STATE;
    } else {
        if (is_configured != NULL) {
            *is_configured = config_is_configured(cfg);
        }
        if (seq != NULL) {
            *seq = chosen->seq;
        }
        s_last_slot = chosen_name[0];

        char reason[96];
        cfg_err_t valid = config_validate(cfg, reason, sizeof(reason));
        if (valid != CFG_OK) {
            ESP_LOGW(TAG, "stored configuration is invalid: %s", reason);
        }
        ESP_LOGI(TAG, "loaded slot %s seq %u schema %u (configured=%d)",
                 chosen_name, (unsigned)chosen->seq, (unsigned)chosen->schema,
                 is_configured != NULL ? (*is_configured ? 1 : 0) : -1);
    }

    slot_free(&a);
    slot_free(&b);
    unlock();
    return result;
}

esp_err_t config_store_save(const app_config_t *cfg)
{
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /* The scratch buffer is shared, so validate and pack under the same lock
     * that the NVS write uses. Packing outside the lock lets a second writer
     * overwrite the payload while it is being stored (CRC would no longer match
     * what was written). */
    lock();

    char reason[96];
    cfg_err_t valid = config_validate(cfg, reason, sizeof(reason));
    if (valid != CFG_OK) {
        ESP_LOGE(TAG, "refusing to save invalid configuration: %s", reason);
        unlock();
        return ESP_ERR_INVALID_ARG;
    }

    size_t payload_len = config_pack(cfg, s_blob + HDR_SIZE, CONFIG_PACK_MAX);
    if (payload_len == 0) {
        ESP_LOGE(TAG, "configuration does not fit the %u byte payload buffer",
                 (unsigned)CONFIG_PACK_MAX);
        unlock();
        return ESP_ERR_INVALID_SIZE;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NS_CONFIG, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        unlock();
        return err;
    }

    slot_t a;
    slot_t b;
    esp_err_t err_a = read_slot(handle, KEY_A, &a);
    esp_err_t err_b = read_slot(handle, KEY_B, &b);
    slot_free(&a);
    slot_free(&b);
    if (err_a != ESP_OK || err_b != ESP_OK) {
        nvs_close(handle);
        unlock();
        return (err_a != ESP_OK) ? err_a : err_b;
    }

    /* Write the slot that does not hold the newest valid configuration. */
    const char *key = KEY_A;
    const char *name = "a";
    uint32_t seq = 1;

    if (a.valid && b.valid) {
        if (seq_is_newer(b.seq, a.seq)) {
            key = KEY_A;
            name = "a";
            seq = b.seq + 1;
        } else {
            key = KEY_B;
            name = "b";
            seq = a.seq + 1;
        }
    } else if (a.valid) {
        key = KEY_B;
        name = "b";
        seq = a.seq + 1;
    } else if (b.valid) {
        key = KEY_A;
        name = "a";
        seq = b.seq + 1;
    }

    put_u32(s_blob, CFG_MAGIC);
    put_u16(s_blob + 4, CONFIG_SCHEMA_VERSION);
    put_u32(s_blob + 6, seq);
    put_u16(s_blob + 10, (uint16_t)payload_len);
    put_u32(s_blob + 12, config_crc32(s_blob + HDR_SIZE, payload_len));

    err = nvs_set_blob(handle, key, s_blob, HDR_SIZE + payload_len);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "writing slot %s failed: %s", name, esp_err_to_name(err));
        unlock();
        return err;
    }

    s_last_slot = name[0];
    ESP_LOGI(TAG, "saved slot %s seq %u (%u byte payload)", name, (unsigned)seq,
             (unsigned)payload_len);
    unlock();
    return ESP_OK;
}

esp_err_t config_store_factory_reset(void)
{
    lock();

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NS_CONFIG, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        nvs_erase_key(handle, KEY_A);
        nvs_erase_key(handle, KEY_B);
        err = nvs_commit(handle);
        nvs_close(handle);
    }

    if (err == ESP_OK) {
        esp_err_t hk = nvs_open(NS_HOSTKEY, NVS_READWRITE, &handle);
        if (hk == ESP_OK) {
            nvs_erase_all(handle);
            nvs_commit(handle);
            nvs_close(handle);
        } else if (hk != ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGW(TAG, "cannot open %s namespace: %s", NS_HOSTKEY,
                     esp_err_to_name(hk));
        }
    }

    s_last_slot = '-';
    unlock();

    if (err == ESP_OK) {
        ESP_LOGW(TAG, "factory reset: configuration and host keys erased");
    } else {
        ESP_LOGE(TAG, "factory reset failed: %s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t config_store_slot_status(bool *a_valid, uint32_t *a_seq,
                                   bool *b_valid, uint32_t *b_seq)
{
    lock();

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NS_CONFIG, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        if (a_valid) {
            *a_valid = false;
        }
        if (b_valid) {
            *b_valid = false;
        }
        if (a_seq) {
            *a_seq = 0;
        }
        if (b_seq) {
            *b_seq = 0;
        }
        unlock();
        return ESP_OK;
    }
    if (err != ESP_OK) {
        unlock();
        return err;
    }

    slot_t a;
    slot_t b;
    read_slot(handle, KEY_A, &a);
    read_slot(handle, KEY_B, &b);
    nvs_close(handle);

    if (a_valid) {
        *a_valid = a.valid;
    }
    if (b_valid) {
        *b_valid = b.valid;
    }
    if (a_seq) {
        *a_seq = a.seq;
    }
    if (b_seq) {
        *b_seq = b.seq;
    }

    slot_free(&a);
    slot_free(&b);
    unlock();
    return ESP_OK;
}

char config_store_last_slot(void)
{
    return s_last_slot;
}