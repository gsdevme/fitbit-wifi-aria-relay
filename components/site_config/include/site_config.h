/**
 * @file site_config.h
 * @brief Validation of the relay's per-site configuration.
 *
 * Turns the raw string values of the site config keys (wifi_ssid, wifi_pass,
 * bssid, allow_macs, tx_power, ap_hidden) into a typed, validated struct.
 * Pure C with no ESP-IDF dependency, so it is unit tested on the host; the
 * firmware reads the raw strings from storage and hands them to
 * site_config_parse().
 */

#ifndef SITE_CONFIG_H
#define SITE_CONFIG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** @brief Maximum number of scale MAC addresses in allow_macs. */
#define SITE_CONFIG_MAX_ALLOW 4

/** @brief A 6-byte IEEE 802 MAC address. */
typedef struct {
    uint8_t b[6];
} mac_addr_t;

/** @brief Raw site config values as stored; a NULL member means the key is absent. */
typedef struct {
    const char *wifi_ssid, *wifi_pass, *bssid, *allow_macs, *tx_power, *ap_hidden; /* NULL = absent */
} site_config_raw_t;

/** @brief Validated site config. */
typedef struct {
    char wifi_ssid[33];                     /**< 1-32 bytes, NUL-terminated. */
    char wifi_pass[65];                     /**< WPA2 passphrase or 64-hex PSK. */
    bool bssid_set;                         /**< True when bssid pins the upstream AP. */
    mac_addr_t bssid;                       /**< Upstream AP BSSID; valid when bssid_set. */
    mac_addr_t allow[SITE_CONFIG_MAX_ALLOW]; /**< Scale MACs allowed to associate. */
    size_t allow_count;                     /**< Entries used in allow, 1..SITE_CONFIG_MAX_ALLOW. */
    int8_t tx_power;                        /**< Max TX power in 0.25 dBm units, 8..84. */
    bool ap_hidden;                         /**< True to hide the relay AP's SSID. */
} site_config_t;

/** @brief Result of site_config_parse(): OK or the first key that failed. */
typedef enum {
    SITE_CONFIG_OK = 0,
    SITE_CONFIG_ERR_SSID,
    SITE_CONFIG_ERR_PASS,
    SITE_CONFIG_ERR_BSSID,
    SITE_CONFIG_ERR_ALLOW_MACS,
    SITE_CONFIG_ERR_TX_POWER,
    SITE_CONFIG_ERR_AP_HIDDEN,
} site_config_err_t;

/**
 * @brief Parse a MAC address written as six two-digit hex octets.
 *
 * Octets are separated consistently by ':' or '-'; hex digits may be either
 * case. Nothing else, including surrounding whitespace, is accepted.
 *
 * @param s   The text to parse; NULL is rejected (returns false).
 * @param out Receives the address on success; untouched on failure. Must be
 *            non-NULL.
 * @return true if @p s is a valid MAC address.
 */
bool mac_parse(const char *s, mac_addr_t *out);

/**
 * @brief Validate raw site config values into a typed config.
 *
 * Keys are checked in site_config_err_t order and the first failure is
 * returned. wifi_ssid, wifi_pass, allow_macs and tx_power are required; a
 * NULL one fails with its own error. bssid and ap_hidden are optional, and an
 * empty string counts as absent.
 *
 * - wifi_ssid: 1-32 bytes.
 * - wifi_pass: 8-63 printable ASCII characters, or exactly 64 hex digits.
 * - bssid: a unicast MAC address (see mac_parse()).
 * - allow_macs: 1-4 comma-separated unicast MAC addresses; spaces around each
 *   entry are ignored, empty entries are rejected. The whole value is at most
 *   127 bytes.
 * - tx_power: one or two decimal digits, 8-84 (0.25 dBm units), so "034"
 *   is rejected.
 *
 * A unicast MAC is one that is not all zeros and whose first octet does not
 * have the multicast bit (0x01) set; this also rejects broadcast.
 * - ap_hidden: "0" or "1".
 *
 * @param raw The raw values; must be non-NULL.
 * @param out Receives the config; must be non-NULL, and only meaningful when SITE_CONFIG_OK is returned.
 * @return SITE_CONFIG_OK, or the error for the first invalid key.
 */
site_config_err_t site_config_parse(const site_config_raw_t *raw, site_config_t *out);

/**
 * @brief Describe a parse result for logs.
 *
 * @param err A site_config_parse() result.
 * @return A static string naming the failing key and its rule, e.g.
 *         "wifi_ssid missing or invalid (1-32 bytes)", or "ok".
 */
const char *site_config_err_str(site_config_err_t err);

#endif
