/**
 * @file site_config_nvs.c
 * @brief NVS glue between the `site` partition and site_config_parse().
 *
 * Kept apart from site_config.c so the parser stays free of ESP-IDF and
 * builds in the host tests; this file is compiled only by the firmware.
 */

#include "site_config_nvs.h"

#include "nvs.h"
#include "nvs_flash.h"

#define SITE_PARTITION "site"
#define SITE_NAMESPACE "site"

/**
 * @brief Stack buffers that bound the accepted length of each key.
 *
 * A value longer than its buffer is rejected as that key's parse error.
 */
typedef struct {
    char wifi_ssid[33];
    char wifi_pass[65];
    char bssid[18];
    char allow_macs[128];
    char tx_power[8];
    char ap_hidden[2];
} site_config_bufs_t;

/**
 * @brief Read one string key into a fixed buffer.
 *
 * @param h        Open handle on the `site` namespace.
 * @param key      NVS key name.
 * @param buf      Destination buffer.
 * @param len      Size of @p buf, including the NUL.
 * @param value    Set to @p buf when the key was read, NULL when it is absent.
 * @param err      Set to @p fail_err when the key exists but cannot be read
 *                 (too long for @p buf, flash error) and no
 *                 earlier key has already failed.
 * @param fail_err The parse error that reports this key.
 *
 * Only ESP_ERR_NVS_NOT_FOUND counts as absent. Any other error, including
 * ESP_ERR_NVS_TYPE_MISMATCH for a key stored with a non-string type, is
 * reported as that key's parse error.
 */
static void read_key(nvs_handle_t h, const char *key, char *buf, size_t len,
                     const char **value, site_config_err_t *err,
                     site_config_err_t fail_err)
{
    size_t n = len;
    esp_err_t e = nvs_get_str(h, key, buf, &n);

    *value = NULL;
    if (e == ESP_OK) {
        *value = buf;
    } else if (e != ESP_ERR_NVS_NOT_FOUND && *err == SITE_CONFIG_OK) {
        *err = fail_err;
    }
}

esp_err_t site_config_load(site_config_t *out, site_config_err_t *parse_err)
{
    esp_err_t e = nvs_flash_init_partition(SITE_PARTITION);
    if (e != ESP_OK) {
        return e;
    }

    nvs_handle_t h;
    e = nvs_open_from_partition(SITE_PARTITION, SITE_NAMESPACE, NVS_READONLY, &h);
    if (e != ESP_OK) {
        nvs_flash_deinit_partition(SITE_PARTITION);
        return e;
    }

    site_config_bufs_t b;
    site_config_raw_t raw;
    site_config_err_t read_err = SITE_CONFIG_OK;

    read_key(h, "wifi_ssid", b.wifi_ssid, sizeof b.wifi_ssid, &raw.wifi_ssid, &read_err, SITE_CONFIG_ERR_SSID);
    read_key(h, "wifi_pass", b.wifi_pass, sizeof b.wifi_pass, &raw.wifi_pass, &read_err, SITE_CONFIG_ERR_PASS);
    read_key(h, "bssid", b.bssid, sizeof b.bssid, &raw.bssid, &read_err, SITE_CONFIG_ERR_BSSID);
    read_key(h, "allow_macs", b.allow_macs, sizeof b.allow_macs, &raw.allow_macs, &read_err, SITE_CONFIG_ERR_ALLOW_MACS);
    read_key(h, "tx_power", b.tx_power, sizeof b.tx_power, &raw.tx_power, &read_err, SITE_CONFIG_ERR_TX_POWER);
    read_key(h, "ap_hidden", b.ap_hidden, sizeof b.ap_hidden, &raw.ap_hidden, &read_err, SITE_CONFIG_ERR_AP_HIDDEN);

    nvs_close(h);
    nvs_flash_deinit_partition(SITE_PARTITION);

    site_config_err_t err = site_config_parse(&raw, out);
    if (read_err != SITE_CONFIG_OK && (err == SITE_CONFIG_OK || read_err < err)) {
        err = read_err;
    }
    *parse_err = err;
    return ESP_OK;
}
