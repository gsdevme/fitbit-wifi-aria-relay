/**
 * @file wifi_ap.h
 * @brief Scale-only access point: clones the home network, kicks strangers.
 *
 * The soft-AP runs alongside the upstream station (APSTA) with the home SSID
 * and passphrase, so the Fitbit Aria scale joins it without being set up
 * again. Only stations on the site config's MAC allowlist may stay: any other
 * station is deauthenticated each time it associates. The AP uses the fixed
 * subnet 10.73.0.0/24 (gateway 10.73.0.1); its DHCP server stays stopped
 * until the first upstream lease that carries a DNS server, and then offers
 * that DNS server while NAPT forwards the scale's traffic upstream (see
 * wifi_ap_on_upstream_up()). wifi_sta_start() drives the setup calls; the
 * accessors are safe to call from any task. If wifi_ap_configure() fails, the
 * AP never counts as started and every other function here is a no-op (or
 * reports no scale), so upstream runs alone.
 */

#ifndef WIFI_AP_H
#define WIFI_AP_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_netif.h"

#include "site_config.h"
#include "status_led.h"

/** The AP netif's own address and gateway, as four octets. */
#define WIFI_AP_IP_OCTETS 10, 73, 0, 1
/** The AP subnet's netmask, as four octets. */
#define WIFI_AP_NETMASK_OCTETS 255, 255, 255, 0
/** The AP subnet in CIDR notation, for log messages. */
#define WIFI_AP_SUBNET_STR "10.73.0.0/24"

/**
 * @brief Set the AP config, create the AP netif on its fixed subnet and
 * register the AP events.
 *
 * Call once, after esp_wifi_init() and esp_wifi_set_mode(WIFI_MODE_APSTA),
 * before esp_wifi_start(). First hands the driver the AP config: the home
 * SSID and passphrase, WPA2-PSK with CCMP, PMF capable but not required, at
 * most 2 stations, 802.11b only, starting on channel 1 (in APSTA the AP moves
 * to the upstream link's channel once the station associates). Then gives
 * the AP netif 10.73.0.1/24 with its DHCP server held stopped (esp_netif
 * does not start it when the AP comes up) and registers the AP event
 * handlers, and finally copies the allowlist, hidden flag and TX power from
 * @p cfg. The passphrase is wiped from the local config copy once the driver
 * has it and is never logged. A 64-character value (a 64-hex PSK) is passed
 * whole; ESP-IDF does not document soft-AP support for it, so if the driver
 * rejects the config while the passphrase is 64 characters, the error log
 * says to use the 8-63 character passphrase instead.
 *
 * On failure the AP is left unconfigured, with no AP netif or AP handler left
 * behind: the caller should switch back to WIFI_MODE_STA and carry on
 * upstream-only, and wifi_ap_started() stays false.
 *
 * @param cfg Validated site config; only read during the call.
 * @return ESP_OK, or the error of the first ESP-IDF call that failed (already
 *         logged).
 */
esp_err_t wifi_ap_configure(const site_config_t *cfg);

/**
 * @brief Apply the configured TX power cap, then mark the AP started.
 *
 * Call right after esp_wifi_start() succeeds. Does nothing unless
 * wifi_ap_configure() succeeded. The AP counts as started only once this
 * first apply has finished, so wifi_ap_enforce_tx_power() cannot apply the
 * cap at the same time. The cap applies to the whole radio; on
 * success logs `tx_power set to <N> (0.25 dBm)` with the value read back from
 * the driver (the requested value if it cannot be read). A failure is logged
 * with the value and otherwise ignored, so it never stops the relay.
 */
void wifi_ap_on_wifi_started(void);

/**
 * @brief Re-apply the configured TX power cap if the driver replaced it.
 *
 * With the default AUTO country policy the driver can change the cap when the
 * station joins upstream, so wifi_sta.c calls this on every association and
 * got-IP, on the default event loop task. Does nothing unless the AP started.
 * If no apply has succeeded yet, applies the configured cap and logs
 * `tx_power set to ...`. If the last apply's read-back failed, the first
 * successful read records the effective value: if it differs from the
 * configured cap, the cap is set again, the value read back is recorded and
 * `tx_power set to ...` is logged, so a driver that rounds the cap is not
 * reported as drift. Once the effective value is known, compares the
 * driver's current cap with it; on a mismatch, sets the configured cap again
 * and logs a drift warning. Failures are logged and otherwise ignored.
 */
void wifi_ap_enforce_tx_power(void);

/**
 * @brief Read the radio's current TX power cap from the driver.
 *
 * @param[out] out Receives the cap in 0.25 dBm units; must be non-NULL.
 * @return true on success; false (logged at debug level, since main.c polls
 *         it every 10 s) if the driver cannot report it, for example before
 *         Wi-Fi has started.
 */
bool wifi_ap_tx_power(int8_t *out);

/**
 * @brief Whether the access point is running.
 *
 * @return true once wifi_ap_configure() succeeded and Wi-Fi started.
 */
bool wifi_ap_started(void);

/**
 * @brief Whether the access point hides its SSID.
 *
 * @return The ap_hidden value copied by wifi_ap_configure(), false before.
 */
bool wifi_ap_hidden(void);

/**
 * @brief Whether an allowlisted station (the scale) is associated.
 *
 * Asks the driver for its current station list, so repeated associations
 * cannot make the answer drift.
 *
 * @return true if any associated station is on the allowlist; false if none
 *         is, the AP is not started, or the list cannot be read.
 */
bool wifi_ap_scale_connected(void);

/** Forwarding state of the access point, from wifi_ap_forwarding(). */
typedef enum {
    WIFI_AP_FWD_WAITING, /**< DHCP held stopped: no upstream lease with a DNS server yet. */
    WIFI_AP_FWD_ON,      /**< DHCP offers the upstream DNS server and NAPT forwards. */
    WIFI_AP_FWD_OVERLAP, /**< The upstream network overlaps 10.73.0.0/24: DHCP stopped. */
    WIFI_AP_FWD_NO_NAPT, /**< DHCP offers the upstream DNS server but NAPT failed to enable: nothing is forwarded. */
} wifi_ap_fwd_t;

/**
 * @brief Start or refresh forwarding for a new upstream lease.
 *
 * Called by wifi_sta.c on every got-IP, on the default event loop task. Does
 * nothing unless the AP started. In order:
 * 1. If the upstream network overlaps 10.73.0.0/24 under the wider of their
 *    netmasks, logs an error naming the upstream network (address and
 *    netmask) and 10.73.0.0/24, stops DHCP (already stopped is fine), sets
 *    the state to WIFI_AP_FWD_OVERLAP and returns. NAPT, if on, stays on. A 0
 *    upstream netmask skips the check.
 * 2. If @p dns is NULL, logs `dhcp waiting: upstream gave no dns` and returns,
 *    leaving DHCP, NAPT and the state as they are, except that
 *    WIFI_AP_FWD_OVERLAP becomes WIFI_AP_FWD_WAITING.
 * 3. If the state is WIFI_AP_FWD_ON or WIFI_AP_FWD_NO_NAPT and @p dns is the
 *    DNS server already offered, leaves DHCP running, so a lease renewal does
 *    not drop its lease table: it only retries the NAPT enable if an earlier
 *    one failed (as in step 5), moves WIFI_AP_FWD_NO_NAPT to WIFI_AP_FWD_ON
 *    when the retry succeeds, and returns.
 * 4. Stops DHCP, sets @p dns as the AP netif's main DNS server, turns on the
 *    DNS option in offers, sets the lease time to 10 minutes and starts DHCP.
 *    A failure is logged and returns: if DHCP had already been stopped the
 *    state becomes WIFI_AP_FWD_WAITING, so the next lease restarts DHCP
 *    even with the same DNS server; otherwise it is unchanged.
 * 5. Enables NAPT on the AP netif unless an earlier call did, logging
 *    `napt on` when it succeeds; a failure is logged and retried on the next
 *    got-IP, even one with an unchanged DNS server (step 3).
 * 6. Sets the state to WIFI_AP_FWD_ON, or WIFI_AP_FWD_NO_NAPT if step 5
 *    failed, with @p dns recorded, and logs `dhcp offering dns <ip>`.
 *
 * @param upstream The upstream lease's address and netmask; must be non-NULL.
 * @param dns      The lease's DNS server, or NULL when it had none.
 */
void wifi_ap_on_upstream_up(const esp_netif_ip_info_t *upstream, const esp_ip4_addr_t *dns);

/**
 * @brief Read the forwarding state, and the DNS server being offered.
 *
 * Safe to call from any task.
 *
 * @param[out] dns_out Receives the DNS server offered when the state is
 *                     WIFI_AP_FWD_ON or WIFI_AP_FWD_NO_NAPT, otherwise left
 *                     untouched; must be non-NULL.
 * @return The forwarding state; WIFI_AP_FWD_WAITING before the AP started.
 */
wifi_ap_fwd_t wifi_ap_forwarding(esp_ip4_addr_t *dns_out);

/**
 * @brief LED state to show while the upstream link is up.
 *
 * @return STATUS_LED_SCALE if the scale is associated, else STATUS_LED_UP.
 */
status_led_state_t wifi_ap_led_when_up(void);

#endif
