#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CONFIG_JSON_VERSION 1

typedef struct {
    uint16_t bitrate1; /* kbit/s */
    uint16_t bitrate2; /* kbit/s */
    bool listen_only1;
    bool forwarding;
    uint8_t xtal_mhz; /* XL2515 crystal: 0 = detect, else 8/12/16/20 */
    char wifi_ssid[33];
    char wifi_pass[65];
    char admin_salt[17]; /* hex */
    char admin_hash[65]; /* hex sha256(salt + password), empty = auth off */
    char ap_pass[64];    /* fallback access point WPA2 password, 8-63 chars */
    /*
     * Timed unblock: when the trigger ID appears on unlock_bus, the
     * blocklist is ignored in both directions for unlock_ms, once. Frames
     * that keep arriving do not extend it; the trigger has to stay silent
     * for unlock_gap_ms before it can open the window again.
     */
    bool unlock_enabled;
    bool unlock_ext;
    uint8_t unlock_bus;  /* 1 or 2: the bus the trigger is received on */
    uint32_t unlock_id;
    uint32_t unlock_ms;
    uint32_t unlock_gap_ms;
} config_t;

#define UNLOCK_BUS_DEFAULT 2
#define UNLOCK_ID_DEFAULT 0x18F00503u /* extended */
#define UNLOCK_MS_DEFAULT 1000
#define UNLOCK_MS_MIN 1
#define UNLOCK_MS_MAX 600000 /* 10 minutes */
#define UNLOCK_GAP_DEFAULT 500
#define UNLOCK_GAP_MIN 10
#define UNLOCK_GAP_MAX 600000

/* Fallback access point: SSID is AP_SSID_PREFIX "-XXXX" (end of the MAC). */
#define AP_SSID_PREFIX "CAN-Filter"
#define AP_PASS_DEFAULT "vtron123"

extern config_t g_cfg;

/* ---- config_json.c: portable, also built for the host unit tests ---- */

void config_defaults(config_t *cfg);
/* Factory blocklist: 0x182 and 0x427. */
void config_default_filters(void);
bool config_bitrate_valid(int kbps);
bool config_xtal_valid(int mhz);
/* Timed unblock trigger: bus 1 or 2, a standard ID up to 0x7FF, times in range. */
bool config_unlock_valid(int bus, uint32_t id, bool ext, long ms, long gap_ms);
/* WPA2 needs 8 to 63 printable ASCII characters. */
bool config_ap_pass_valid(const char *pass);
/* Parses "0x1A2" or "1A2" (always hex). */
bool config_parse_hex_id(const char *s, uint32_t *id);
/* A CAN ID in JSON: either a number or a hex string. */
struct cJSON;
bool config_json_id(const struct cJSON *item, uint32_t *id);
/*
 * Apply an "unlock" object ({enabled, bus, id, ext, delay_ms, rearm_ms}; missing keys
 * keep their value) to *cfg. Nothing is changed unless all of it is valid.
 */
bool config_unlock_from_json(const struct cJSON *obj, config_t *cfg, char *err, size_t err_len);

/* Returns a malloc'd JSON string (config + blocklist, no secrets). */
char *config_to_json(const config_t *cfg);
/*
 * Validate and apply a JSON document to *cfg and the blocklist. Nothing is
 * changed unless the whole document is valid. Missing keys keep their value.
 */
bool config_from_json(const char *json, config_t *cfg, char *err, size_t err_len);

/* ---- config.c: device side ---- */

void config_init(void);
/* Schedule a save 1 s after the last change. */
void config_mark_dirty(void);
void config_save_now(void);
/* Erase the stored settings (DBC files are kept). Caller reboots. */
void config_factory_reset(void);

/* Empty or NULL password turns authentication off. */
void config_set_admin_password(const char *password);
bool config_admin_enabled(void);
bool config_check_admin_password(const char *password);
