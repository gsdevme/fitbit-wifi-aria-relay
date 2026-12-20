/**
 * @file wifi_sta.h
 * @brief Upstream Wi-Fi station: join, reconnect with backoff, DNS capture.
 *
 * Joins the upstream network named in the site config (optionally pinned to
 * one BSSID), reconnects forever on a capped exponential backoff, and records
 * the IP address and main DNS server handed out by DHCP. The status LED shows
 * the link state. All accessors are safe to call from any task.
 */

#ifndef WIFI_STA_H
#define WIFI_STA_H

#include <stdbool.h>

#include "esp_err.h"
#include "esp_netif_ip_addr.h"

#include "site_config.h"

/** @brief Upstream link state. */
typedef enum {
    WIFI_STA_STOPPED,    /**< wifi_sta_start() not called or failed. */
    WIFI_STA_CONNECTING, /**< Joining, or waiting to retry after a disconnect. */
    WIFI_STA_UP,         /**< Associated and holding a DHCP lease. */
} wifi_sta_state_t;

/**
 * @brief Bring up the Wi-Fi station and start joining the upstream network.
 *
 * Initialises esp_netif, the default event loop and the Wi-Fi driver in
 * APSTA mode, configures the scale access point (wifi_ap_configure()), then
 * starts Wi-Fi and applies the TX power cap; joining and reconnecting carry
 * on from event handlers. If the access point cannot be configured, the
 * error is logged, the mode goes back to STA and the station still starts
 * (wifi_ap_started() stays false).
 * Driver config storage is set to RAM, so the passphrase is never written to
 * the default `nvs` partition.
 * Call once, with a config that passed validation. On failure the error is
 * logged, the LED is turned off, the state stays WIFI_STA_STOPPED and the
 * access point is not started.
 *
 * @param cfg Validated site config; only read during the call.
 * @return ESP_OK, or the error of the first ESP-IDF call that failed.
 */
esp_err_t wifi_sta_start(const site_config_t *cfg);

/**
 * @brief Current upstream link state.
 *
 * @return The state as last set by the Wi-Fi and IP event handlers.
 */
wifi_sta_state_t wifi_sta_state(void);

/**
 * @brief Main DNS server of the current or most recent DHCP lease.
 *
 * Cleared on each new lease and set again only if that lease carries a DNS
 * server. The value is kept across a disconnect until the next lease.
 *
 * @param out Receives the address when true is returned. Must be non-NULL.
 * @return false until a lease with a non-zero DNS server has been obtained,
 *         and after a lease that carried none.
 */
bool wifi_sta_upstream_dns(esp_ip4_addr_t *out);

/**
 * @brief The station's current IPv4 address.
 *
 * @param out Receives the address when true is returned. Must be non-NULL.
 * @return false unless the state is WIFI_STA_UP.
 */
bool wifi_sta_ip(esp_ip4_addr_t *out);

#endif
