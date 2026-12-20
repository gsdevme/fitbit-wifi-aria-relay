/**
 * @file site_config.c
 * @brief Site config validation; see site_config.h for the rules per key.
 *
 * Character classification is done by hand rather than with <ctype.h> so the
 * result never depends on the C locale.
 */

#include "site_config.h"

#include <string.h>

#define MAC_TEXT_LEN 17
#define SSID_MAX_LEN 32
#define PASS_MIN_LEN 8
#define PASS_MAX_LEN 63
#define PSK_HEX_LEN 64
#define TX_POWER_MIN 8
#define TX_POWER_MAX 84
#define TX_POWER_MAX_DIGITS 2

/** @brief Value of hex digit @p c, or -1 if it is not one. */
static int hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

/** @brief True when the field is absent: NULL or empty. */
static bool is_absent(const char *s)
{
    return s == NULL || s[0] == '\0';
}

/**
 * @brief Parse exactly MAC_TEXT_LEN characters at @p s as a MAC address.
 *
 * @p s need not be NUL-terminated after those characters.
 */
static bool mac_parse_n(const char *s, mac_addr_t *out)
{
    mac_addr_t mac;
    char sep = s[2];

    if (sep != ':' && sep != '-') {
        return false;
    }
    for (size_t i = 0; i < 6; i++) {
        const char *octet = s + i * 3;
        int hi = hex_value(octet[0]);
        int lo = hi < 0 ? -1 : hex_value(octet[1]);

        if (lo < 0 || (i < 5 && octet[2] != sep)) {
            return false;
        }
        mac.b[i] = (uint8_t)(hi << 4 | lo);
    }
    *out = mac;
    return true;
}

bool mac_parse(const char *s, mac_addr_t *out)
{
    if (s == NULL || strlen(s) != MAC_TEXT_LEN) {
        return false;
    }
    return mac_parse_n(s, out);
}

/**
 * @brief True for a MAC usable as a station or AP address.
 *
 * Rejects the all-zero address and any group address (multicast bit set in
 * the first octet), which includes broadcast.
 */
static bool mac_is_unicast(const mac_addr_t *mac)
{
    static const mac_addr_t zero = {{0}};

    return (mac->b[0] & 0x01) == 0 && memcmp(mac->b, zero.b, sizeof zero.b) != 0;
}

/** @brief True for a 1-32 byte SSID. */
static bool ssid_valid(const char *s)
{
    size_t len;

    if (s == NULL) {
        return false;
    }
    len = strlen(s);
    return len >= 1 && len <= SSID_MAX_LEN;
}

/** @brief True for 8-63 printable ASCII characters or a 64-digit hex PSK. */
static bool pass_valid(const char *s)
{
    size_t len;

    if (s == NULL) {
        return false;
    }
    len = strlen(s);
    if (len == PSK_HEX_LEN) {
        for (size_t i = 0; i < len; i++) {
            if (hex_value(s[i]) < 0) {
                return false;
            }
        }
        return true;
    }
    if (len < PASS_MIN_LEN || len > PASS_MAX_LEN) {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        if (s[i] < 0x20 || s[i] > 0x7e) {
            return false;
        }
    }
    return true;
}

/** @brief Parse 1-SITE_CONFIG_MAX_ALLOW comma-separated MACs into @p out. */
static bool allow_macs_parse(const char *s, site_config_t *out)
{
    size_t count = 0;

    if (s == NULL) {
        return false;
    }
    for (;;) {
        const char *start = s;
        const char *end;

        while (*start == ' ') {
            start++;
        }
        end = start;
        while (*end != ',' && *end != '\0') {
            end++;
        }
        s = end;
        while (end > start && end[-1] == ' ') {
            end--;
        }
        if (count == SITE_CONFIG_MAX_ALLOW || end - start != MAC_TEXT_LEN ||
            !mac_parse_n(start, &out->allow[count]) || !mac_is_unicast(&out->allow[count])) {
            return false;
        }
        count++;
        if (*s == '\0') {
            break;
        }
        s++;
    }
    out->allow_count = count;
    return true;
}

/** @brief Parse a 1-2 digit tx_power in TX_POWER_MIN..TX_POWER_MAX. */
static bool tx_power_parse(const char *s, int8_t *out)
{
    int value = 0;

    if (is_absent(s) || strlen(s) > TX_POWER_MAX_DIGITS) {
        return false;
    }
    for (; *s != '\0'; s++) {
        if (*s < '0' || *s > '9') {
            return false;
        }
        value = value * 10 + (*s - '0');
        if (value > TX_POWER_MAX) {
            return false;
        }
    }
    if (value < TX_POWER_MIN) {
        return false;
    }
    *out = (int8_t)value;
    return true;
}

/** @brief Parse an optional "0"/"1" flag; absent means false. */
static bool flag_parse(const char *s, bool *out)
{
    if (is_absent(s)) {
        *out = false;
        return true;
    }
    if (strcmp(s, "0") == 0 || strcmp(s, "1") == 0) {
        *out = s[0] == '1';
        return true;
    }
    return false;
}

site_config_err_t site_config_parse(const site_config_raw_t *raw, site_config_t *out)
{
    memset(out, 0, sizeof *out);

    if (!ssid_valid(raw->wifi_ssid)) {
        return SITE_CONFIG_ERR_SSID;
    }
    strcpy(out->wifi_ssid, raw->wifi_ssid);

    if (!pass_valid(raw->wifi_pass)) {
        return SITE_CONFIG_ERR_PASS;
    }
    strcpy(out->wifi_pass, raw->wifi_pass);

    if (!is_absent(raw->bssid)) {
        if (!mac_parse(raw->bssid, &out->bssid) || !mac_is_unicast(&out->bssid)) {
            return SITE_CONFIG_ERR_BSSID;
        }
        out->bssid_set = true;
    }

    if (!allow_macs_parse(raw->allow_macs, out)) {
        return SITE_CONFIG_ERR_ALLOW_MACS;
    }

    if (!tx_power_parse(raw->tx_power, &out->tx_power)) {
        return SITE_CONFIG_ERR_TX_POWER;
    }

    if (!flag_parse(raw->ap_hidden, &out->ap_hidden)) {
        return SITE_CONFIG_ERR_AP_HIDDEN;
    }

    return SITE_CONFIG_OK;
}

const char *site_config_err_str(site_config_err_t err)
{
    switch (err) {
    case SITE_CONFIG_OK:
        return "ok";
    case SITE_CONFIG_ERR_SSID:
        return "wifi_ssid missing or invalid (1-32 bytes)";
    case SITE_CONFIG_ERR_PASS:
        return "wifi_pass missing or invalid (8-63 printable ASCII or 64 hex digits)";
    case SITE_CONFIG_ERR_BSSID:
        return "bssid invalid (unicast aa:bb:cc:dd:ee:ff)";
    case SITE_CONFIG_ERR_ALLOW_MACS:
        return "allow_macs missing or invalid (1-4 comma-separated unicast MACs)";
    case SITE_CONFIG_ERR_TX_POWER:
        return "tx_power missing or invalid (8-84, 1-2 digits, 0.25 dBm units)";
    case SITE_CONFIG_ERR_AP_HIDDEN:
        return "ap_hidden invalid (0 or 1)";
    }
    return "unknown site_config error";
}
