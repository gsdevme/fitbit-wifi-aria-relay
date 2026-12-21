/**
 * @file wifi_ap.c
 * @brief Scale-only access point: clones the home network, kicks strangers.
 *
 * Event flow (default event loop task):
 * - WIFI_EVENT_AP_STACONNECTED from a MAC not on the allowlist: look up its
 *   current AID, deauthenticate it and log the kick (skipped if it has already
 *   left). This runs on every association, so a station that retries is
 *   kicked again each time.
 * - WIFI_EVENT_AP_STACONNECTED from an allowlisted MAC: log it and, while the
 *   upstream link is up, show the scale LED pattern.
 * - WIFI_EVENT_AP_STADISCONNECTED from an allowlisted MAC: log it and, while
 *   the upstream link is up, recompute the LED from the driver's station
 *   list, ignoring the departing MAC in case the driver still lists it.
 *   Disconnects of other stations (including kicked ones) leave the LED as
 *   is.
 *
 * Whether the scale is connected is always derived from
 * esp_wifi_ap_get_sta_list() rather than a counter, so duplicate or missed
 * events cannot make it drift. Upstream trouble wins the LED: these handlers
 * only touch it while the station is up, and wifi_sta.c asks
 * wifi_ap_led_when_up() when the link comes back.
 *
 * The AP netif uses the fixed subnet AP_SUBNET_STR (gateway AP_IP_OCTETS)
 * rather than the default 192.168.4.0/24, which many home LANs use. The AP
 * starts on channel AP_START_CHANNEL; in APSTA it moves to the upstream
 * link's channel once the station associates.
 *
 * The AP reuses the site config's wifi_pass, which may be an 8-63 character
 * passphrase or a 64-hex PSK. ESP-IDF v5.5.7 does not document whether the
 * soft-AP accepts a 64-hex PSK; if esp_wifi_set_config() rejects one, that
 * is logged with the fix (use the passphrase form), and the station carries
 * on upstream-only.
 *
 * The AP netif's DHCP server is held stopped from boot until the first
 * upstream lease that carries a DNS server: wifi_ap_on_upstream_up() then
 * sets that server as the DHCP DNS offer, starts DHCP and enables NAPT from
 * the AP subnet out through the upstream link, so the scale never gets a
 * lease it cannot resolve names with. Explicitly stopping DHCP at boot also
 * stops esp_netif from starting it by itself when the AP interface comes up.
 *
 * The country policy is left at its AUTO default, so the driver may replace
 * the TX power cap when the station joins upstream; wifi_sta.c calls
 * wifi_ap_enforce_tx_power() on every association and got-IP to put it back.
 *
 * wifi_ap_configure() runs the driver config calls first, since they leave
 * nothing to undo, then creates the netif and registers the handlers, undoing
 * those on failure, and publishes the copied settings only once all of it has
 * succeeded. If it fails, the AP is never marked started and every public
 * function here becomes a no-op (or reports no scale), so the station can run
 * upstream-only.
 *
 * wifi_ap_on_wifi_started() (main task) marks the AP started only after its
 * TX power apply has finished, and wifi_ap_enforce_tx_power() (event loop
 * task) does nothing until then, so the two never apply the cap concurrently
 * and the boot apply is logged once.
 *
 * The allowlist, hidden flag, TX power state, forwarding state and
 * configured/started flags are read from other tasks, so every access goes
 * through a portMUX critical section. The AP netif handle and the NAPT flag
 * are written before the AP starts or only on the event loop task, so they
 * need no lock. Failures are logged and never abort.
 */

#include "wifi_ap.h"

#include <string.h>

#include "dhcpserver/dhcpserver.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"

#include "allowlist.h"
#include "subnet.h"
#include "wifi_sta.h"

static const char *TAG = "wifi_ap";

#define AP_MAX_CONNECTION 2
#define AP_START_CHANNEL 1
#define PSK_HEX_LEN 64
#define AP_IP_OCTETS 10, 73, 0, 1
#define AP_NETMASK_OCTETS 255, 255, 255, 0
#define AP_SUBNET_STR "10.73.0.0/24"
#define AP_LEASE_MINUTES 10

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static mac_addr_t s_allow[SITE_CONFIG_MAX_ALLOW];
static size_t s_allow_count;
static bool s_hidden;
static int8_t s_tx_power;
static int8_t s_tx_power_effective;
static bool s_tx_power_known;
static bool s_tx_power_applied;
static bool s_configured;
static bool s_started;
static esp_netif_t *s_ap_netif;
static wifi_ap_fwd_t s_fwd = WIFI_AP_FWD_WAITING;
static esp_ip4_addr_t s_fwd_dns;
static bool s_napt_on;

/**
 * @brief Test a station MAC against the copied allowlist.
 *
 * @param mac Station MAC address, 6 bytes.
 * @return true if @p mac is on the allowlist.
 */
static bool is_allowed(const uint8_t mac[6])
{
    taskENTER_CRITICAL(&s_lock);
    bool allowed = allowlist_contains(s_allow, s_allow_count, mac);
    taskEXIT_CRITICAL(&s_lock);
    return allowed;
}

/**
 * @brief Whether an allowlisted station other than @p ignore is associated.
 *
 * @param ignore MAC to skip (a station that is disconnecting but may still be
 *               listed), or NULL to skip none.
 * @return true if such a station is in the driver's station list; false if
 *         none is, or the list cannot be read.
 */
static bool scale_connected_except(const uint8_t *ignore)
{
    wifi_sta_list_t list;
    esp_err_t e = esp_wifi_ap_get_sta_list(&list);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_ap_get_sta_list failed: %s", esp_err_to_name(e));
        return false;
    }
    for (int i = 0; i < list.num; i++) {
        const uint8_t *mac = list.sta[i].mac;
        if (ignore != NULL && memcmp(mac, ignore, 6) == 0) {
            continue;
        }
        if (is_allowed(mac)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Deauthenticate a station that is not on the allowlist.
 *
 * The AID is looked up from the MAC rather than taken from the event, which
 * may be stale by the time the event loop runs. If the lookup fails or yields
 * AID 0, the station has already left and nothing is sent.
 *
 * @param mac Station MAC address, 6 bytes.
 */
static void kick(const uint8_t mac[6])
{
    uint16_t aid = 0;
    esp_err_t e = esp_wifi_ap_get_sta_aid(mac, &aid);
    if (e != ESP_OK || aid == 0) {
        ESP_LOGD(TAG, "station " MACSTR " already gone, not kicked", MAC2STR(mac));
        return;
    }
    ESP_LOGW(TAG, "kicked " MACSTR " (not on allowlist)", MAC2STR(mac));
    e = esp_wifi_deauth_sta(aid);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_deauth_sta " MACSTR " failed: %s", MAC2STR(mac), esp_err_to_name(e));
    }
}

/**
 * @brief Handle an association: kick strangers, show the scale.
 *
 * @param ev The station-connected event data.
 */
static void on_sta_connected(const wifi_event_ap_staconnected_t *ev)
{
    if (!is_allowed(ev->mac)) {
        kick(ev->mac);
        return;
    }
    ESP_LOGI(TAG, "scale connected " MACSTR, MAC2STR(ev->mac));
    if (wifi_sta_state() == WIFI_STA_UP) {
        status_led_set(STATUS_LED_SCALE);
    }
}

/**
 * @brief Handle a disconnect: drop the scale pattern once no scale is left.
 *
 * @param ev The station-disconnected event data.
 */
static void on_sta_disconnected(const wifi_event_ap_stadisconnected_t *ev)
{
    if (!is_allowed(ev->mac)) {
        ESP_LOGD(TAG, "station " MACSTR " disconnected", MAC2STR(ev->mac));
        return;
    }
    ESP_LOGI(TAG, "scale disconnected " MACSTR, MAC2STR(ev->mac));
    if (wifi_sta_state() == WIFI_STA_UP) {
        status_led_set(scale_connected_except(ev->mac) ? STATUS_LED_SCALE : STATUS_LED_UP);
    }
}

/**
 * @brief Default event loop handler for the AP station events.
 *
 * @param arg        Unused.
 * @param base       WIFI_EVENT.
 * @param id         WIFI_EVENT_AP_STACONNECTED or WIFI_EVENT_AP_STADISCONNECTED.
 * @param event_data The event's data, typed by @p id.
 */
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *event_data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        on_sta_connected(event_data);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED) {
        on_sta_disconnected(event_data);
    }
}

/**
 * @brief Log a failed setup call.
 *
 * @param what Name of the call that failed.
 * @param e    Its error.
 * @return @p e, so callers can return it directly.
 */
static esp_err_t fail(const char *what, esp_err_t e)
{
    ESP_LOGE(TAG, "%s failed: %s", what, esp_err_to_name(e));
    return e;
}

/**
 * @brief Stop the AP netif's DHCP server, tolerating one already stopped.
 *
 * Leaves the server in esp_netif's explicitly-stopped state, in which it is
 * not started by itself when the AP interface comes up.
 *
 * @param netif The AP netif.
 * @return ESP_OK, or the error of the stop call (already logged).
 */
static esp_err_t stop_dhcps(esp_netif_t *netif)
{
    esp_err_t e = esp_netif_dhcps_stop(netif);
    if (e != ESP_OK && e != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
        return fail("esp_netif_dhcps_stop(AP)", e);
    }
    return ESP_OK;
}

/**
 * @brief Give the AP netif its fixed subnet, with its DHCP server held
 * stopped.
 *
 * Stops the DHCP server (already stopped is fine) and sets the address,
 * gateway and netmask. The server stays stopped, and esp_netif does not start
 * it when the AP interface comes up, until wifi_ap_on_upstream_up() starts it
 * with a DNS offer.
 *
 * @param netif The AP netif.
 * @return ESP_OK, or the error of the first call that failed (already
 *         logged).
 */
static esp_err_t set_ap_subnet(esp_netif_t *netif)
{
    esp_err_t e = stop_dhcps(netif);
    if (e != ESP_OK) {
        return e;
    }
    esp_netif_ip_info_t ip_info = {0};
    esp_netif_set_ip4_addr(&ip_info.ip, AP_IP_OCTETS);
    esp_netif_set_ip4_addr(&ip_info.gw, AP_IP_OCTETS);
    esp_netif_set_ip4_addr(&ip_info.netmask, AP_NETMASK_OCTETS);
    if ((e = esp_netif_set_ip_info(netif, &ip_info)) != ESP_OK) {
        return fail("esp_netif_set_ip_info(AP)", e);
    }
    return ESP_OK;
}

/**
 * @brief Record the TX power cap the driver reports keeping.
 *
 * Once recorded, wifi_ap_enforce_tx_power() compares the driver's cap with
 * this value rather than the configured one, so a driver that rounds the
 * configured value is not mistaken for drift.
 *
 * @param effective The cap read back from the driver, in 0.25 dBm units.
 */
static void record_effective(int8_t effective)
{
    taskENTER_CRITICAL(&s_lock);
    s_tx_power_effective = effective;
    s_tx_power_known = true;
    taskEXIT_CRITICAL(&s_lock);
}

/**
 * @brief Set the radio's TX power cap and record the value the driver kept.
 *
 * The driver may round the requested value to a level it supports, so the
 * value read back afterwards is what wifi_ap_enforce_tx_power() compares
 * against. A failure is logged with the value and otherwise ignored.
 *
 * @param power          Requested cap, in 0.25 dBm units.
 * @param[out] effective Receives the cap read back from the driver, or
 *                       @p power if it cannot be read; must be non-NULL.
 * @return true if the driver accepted the cap.
 */
static bool set_tx_power(int8_t power, int8_t *effective)
{
    esp_err_t e = esp_wifi_set_max_tx_power(power);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_set_max_tx_power(%d) failed: %s", (int)power, esp_err_to_name(e));
        return false;
    }
    taskENTER_CRITICAL(&s_lock);
    s_tx_power_applied = true;
    taskEXIT_CRITICAL(&s_lock);
    if (wifi_ap_tx_power(effective)) {
        record_effective(*effective);
    } else {
        *effective = power;
    }
    return true;
}

/**
 * @brief Apply the configured TX power cap and log the effective value.
 *
 * @param power The configured cap, in 0.25 dBm units.
 */
static void apply_tx_power(int8_t power)
{
    int8_t effective;
    if (set_tx_power(power, &effective)) {
        ESP_LOGI(TAG, "tx_power set to %d (0.25 dBm)", (int)effective);
    }
}

/**
 * @brief Hand the AP config to the driver and select 802.11b on the AP.
 *
 * Copies the SSID and passphrase by length, so a 32-byte SSID or a 64-hex PSK
 * fills its field without a terminator, and wipes the local copy once the
 * driver has it. Both calls only store settings in the driver, so a failure
 * leaves nothing to undo. ESP-IDF v5.5.7 does not document whether the
 * soft-AP accepts a 64-hex PSK, so if the driver rejects the config while the
 * passphrase is 64 characters, that cause is logged as well.
 *
 * @param cfg Validated site config.
 * @return ESP_OK, or the error of the call that failed (already logged).
 */
static esp_err_t set_ap_driver_config(const site_config_t *cfg)
{
    wifi_config_t wcfg = {0};
    size_t ssid_len = strnlen(cfg->wifi_ssid, sizeof wcfg.ap.ssid);
    size_t pass_len = strnlen(cfg->wifi_pass, sizeof wcfg.ap.password);
    memcpy(wcfg.ap.ssid, cfg->wifi_ssid, ssid_len);
    wcfg.ap.ssid_len = (uint8_t)ssid_len;
    memcpy(wcfg.ap.password, cfg->wifi_pass, pass_len);
    wcfg.ap.channel = AP_START_CHANNEL;
    wcfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    wcfg.ap.pairwise_cipher = WIFI_CIPHER_TYPE_CCMP;
    wcfg.ap.pmf_cfg.required = false;
    wcfg.ap.max_connection = AP_MAX_CONNECTION;
    wcfg.ap.ssid_hidden = cfg->ap_hidden ? 1 : 0;

    esp_err_t e = esp_wifi_set_config(WIFI_IF_AP, &wcfg);
    memset(&wcfg, 0, sizeof wcfg);
    if (e != ESP_OK) {
        if (pass_len == PSK_HEX_LEN) {
            ESP_LOGE(TAG, "AP rejected the 64-hex PSK; use the 8-63 character passphrase in site config");
        }
        return fail("esp_wifi_set_config(AP)", e);
    }
    if ((e = esp_wifi_set_protocol(WIFI_IF_AP, WIFI_PROTOCOL_11B)) != ESP_OK) {
        return fail("esp_wifi_set_protocol(AP)", e);
    }
    return ESP_OK;
}

/**
 * @brief Create the AP netif on its fixed subnet and register the AP events.
 *
 * Keeps the netif handle for wifi_ap_on_upstream_up() once all of it has
 * succeeded. Undoes its own work on failure: unregisters any handler it
 * registered and destroys the netif, so a failed setup leaves no AP netif or
 * handler behind.
 *
 * @return ESP_OK, or the error of the call that failed (already logged).
 */
static esp_err_t attach_ap_netif(void)
{
    esp_netif_t *netif = esp_netif_create_default_wifi_ap();
    if (netif == NULL) {
        return fail("esp_netif_create_default_wifi_ap", ESP_FAIL);
    }
    esp_err_t e = set_ap_subnet(netif);
    if (e != ESP_OK) {
        esp_netif_destroy_default_wifi(netif);
        return e;
    }
    if ((e = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_AP_STACONNECTED, on_event, NULL)) != ESP_OK) {
        esp_netif_destroy_default_wifi(netif);
        return fail("register WIFI_EVENT_AP_STACONNECTED", e);
    }
    if ((e = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_AP_STADISCONNECTED, on_event, NULL)) != ESP_OK) {
        esp_event_handler_unregister(WIFI_EVENT, WIFI_EVENT_AP_STACONNECTED, on_event);
        esp_netif_destroy_default_wifi(netif);
        return fail("register WIFI_EVENT_AP_STADISCONNECTED", e);
    }
    s_ap_netif = netif;
    return ESP_OK;
}

esp_err_t wifi_ap_configure(const site_config_t *cfg)
{
    esp_err_t e;
    if ((e = set_ap_driver_config(cfg)) != ESP_OK) {
        return e;
    }
    if ((e = attach_ap_netif()) != ESP_OK) {
        return e;
    }

    size_t count = cfg->allow_count < SITE_CONFIG_MAX_ALLOW ? cfg->allow_count : SITE_CONFIG_MAX_ALLOW;
    taskENTER_CRITICAL(&s_lock);
    memcpy(s_allow, cfg->allow, count * sizeof s_allow[0]);
    s_allow_count = count;
    s_hidden = cfg->ap_hidden;
    s_tx_power = cfg->tx_power;
    s_configured = true;
    taskEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

void wifi_ap_on_wifi_started(void)
{
    taskENTER_CRITICAL(&s_lock);
    int8_t power = s_tx_power;
    bool configured = s_configured;
    taskEXIT_CRITICAL(&s_lock);
    if (!configured) {
        return;
    }

    apply_tx_power(power);

    taskENTER_CRITICAL(&s_lock);
    s_started = true;
    taskEXIT_CRITICAL(&s_lock);
}

void wifi_ap_enforce_tx_power(void)
{
    taskENTER_CRITICAL(&s_lock);
    bool started = s_started;
    bool applied = s_tx_power_applied;
    bool known = s_tx_power_known;
    int8_t effective_before = s_tx_power_effective;
    int8_t configured = s_tx_power;
    taskEXIT_CRITICAL(&s_lock);
    if (!started) {
        return;
    }
    if (!applied) {
        apply_tx_power(configured);
        return;
    }

    int8_t now;
    if (!wifi_ap_tx_power(&now)) {
        return;
    }
    if (known && now == effective_before) {
        return;
    }
    if (!known && now == configured) {
        record_effective(now);
        return;
    }
    int8_t effective;
    if (!set_tx_power(configured, &effective)) {
        return;
    }
    if (known) {
        ESP_LOGW(TAG, "tx_power drifted to %d, re-applied %d", (int)now, (int)effective);
    } else {
        ESP_LOGI(TAG, "tx_power set to %d (0.25 dBm)", (int)effective);
    }
}

bool wifi_ap_tx_power(int8_t *out)
{
    esp_err_t e = esp_wifi_get_max_tx_power(out);
    if (e != ESP_OK) {
        ESP_LOGD(TAG, "esp_wifi_get_max_tx_power failed: %s", esp_err_to_name(e));
        return false;
    }
    return true;
}

/**
 * @brief Set the forwarding state, and the DNS offered when DHCP offers one.
 *
 * @param fwd The new state.
 * @param dns The DNS server being offered; read only when @p fwd is
 *            WIFI_AP_FWD_ON or WIFI_AP_FWD_NO_NAPT.
 */
static void set_fwd(wifi_ap_fwd_t fwd, const esp_ip4_addr_t *dns)
{
    taskENTER_CRITICAL(&s_lock);
    s_fwd = fwd;
    if (fwd == WIFI_AP_FWD_ON || fwd == WIFI_AP_FWD_NO_NAPT) {
        s_fwd_dns = *dns;
    }
    taskEXIT_CRITICAL(&s_lock);
}

/**
 * @brief Whether the upstream lease's network overlaps the AP subnet.
 *
 * Compares under the wider of the two netmasks, and logs an error naming the
 * upstream network (address and netmask) and 10.73.0.0/24 when they overlap.
 * A 0 upstream netmask counts as no overlap.
 *
 * @param upstream The upstream lease's address and netmask.
 * @return true if the networks overlap.
 */
static bool upstream_overlaps(const esp_netif_ip_info_t *upstream)
{
    esp_ip4_addr_t ap_ip;
    esp_ip4_addr_t ap_mask;
    esp_netif_set_ip4_addr(&ap_ip, AP_IP_OCTETS);
    esp_netif_set_ip4_addr(&ap_mask, AP_NETMASK_OCTETS);
    if (!subnet_overlaps(ap_ip.addr, ap_mask.addr, upstream->ip.addr, upstream->netmask.addr)) {
        return false;
    }
    esp_ip4_addr_t net = {.addr = upstream->ip.addr & upstream->netmask.addr};
    ESP_LOGE(TAG, "upstream network " IPSTR "/" IPSTR " overlaps AP subnet " AP_SUBNET_STR,
             IP2STR(&net), IP2STR(&upstream->netmask));
    return true;
}

/**
 * @brief Restart the AP's DHCP server offering @p dns as its DNS server.
 *
 * Stops the server (already stopped is fine), sets @p dns as the AP netif's
 * main DNS server, turns on the DNS option in offers, sets the lease time to
 * AP_LEASE_MINUTES and starts the server. esp_netif accepts the option calls
 * only while the server is stopped.
 *
 * @param dns The DNS server to offer.
 * @param[out] stopped Set to true once the server has been stopped, so the
 *                     caller knows whether a failure left it stopped; must
 *                     be non-NULL.
 * @return ESP_OK, or the error of the first call that failed (already
 *         logged).
 */
static esp_err_t offer_dns(const esp_ip4_addr_t *dns, bool *stopped)
{
    *stopped = false;
    esp_err_t e = stop_dhcps(s_ap_netif);
    if (e != ESP_OK) {
        return e;
    }
    *stopped = true;
    esp_netif_dns_info_t dns_info = {.ip = {.type = ESP_IPADDR_TYPE_V4, .u_addr.ip4 = *dns}};
    if ((e = esp_netif_set_dns_info(s_ap_netif, ESP_NETIF_DNS_MAIN, &dns_info)) != ESP_OK) {
        return fail("esp_netif_set_dns_info(AP)", e);
    }
    dhcps_offer_t offer = OFFER_DNS;
    e = esp_netif_dhcps_option(s_ap_netif, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offer, sizeof offer);
    if (e != ESP_OK) {
        return fail("esp_netif_dhcps_option(DOMAIN_NAME_SERVER)", e);
    }
    uint32_t lease = AP_LEASE_MINUTES;
    e = esp_netif_dhcps_option(s_ap_netif, ESP_NETIF_OP_SET, ESP_NETIF_IP_ADDRESS_LEASE_TIME, &lease, sizeof lease);
    if (e != ESP_OK) {
        return fail("esp_netif_dhcps_option(IP_ADDRESS_LEASE_TIME)", e);
    }
    if ((e = esp_netif_dhcps_start(s_ap_netif)) != ESP_OK) {
        return fail("esp_netif_dhcps_start(AP)", e);
    }
    return ESP_OK;
}

/**
 * @brief Enable NAPT on the AP netif unless an earlier call already did.
 *
 * Logs `napt on` the first time it succeeds; a failure is logged and retried
 * on the next call.
 *
 * @return true if NAPT is on, from this call or an earlier one.
 */
static bool enable_napt_once(void)
{
    if (s_napt_on) {
        return true;
    }
    esp_err_t e = esp_netif_napt_enable(s_ap_netif);
    if (e != ESP_OK) {
        fail("esp_netif_napt_enable(AP)", e);
        return false;
    }
    s_napt_on = true;
    ESP_LOGI(TAG, "napt on");
    return true;
}

void wifi_ap_on_upstream_up(const esp_netif_ip_info_t *upstream, const esp_ip4_addr_t *dns)
{
    if (!wifi_ap_started()) {
        return;
    }
    if (upstream_overlaps(upstream)) {
        stop_dhcps(s_ap_netif);
        set_fwd(WIFI_AP_FWD_OVERLAP, NULL);
        return;
    }

    taskENTER_CRITICAL(&s_lock);
    wifi_ap_fwd_t fwd = s_fwd;
    esp_ip4_addr_t offered = s_fwd_dns;
    taskEXIT_CRITICAL(&s_lock);

    if (dns == NULL) {
        ESP_LOGW(TAG, "dhcp waiting: upstream gave no dns");
        if (fwd == WIFI_AP_FWD_OVERLAP) {
            set_fwd(WIFI_AP_FWD_WAITING, NULL);
        }
        return;
    }
    bool offering = fwd == WIFI_AP_FWD_ON || fwd == WIFI_AP_FWD_NO_NAPT;
    if (offering && offered.addr == dns->addr) {
        if (enable_napt_once() && fwd == WIFI_AP_FWD_NO_NAPT) {
            set_fwd(WIFI_AP_FWD_ON, dns);
        }
        return;
    }

    bool stopped;
    if (offer_dns(dns, &stopped) != ESP_OK) {
        if (stopped) {
            set_fwd(WIFI_AP_FWD_WAITING, NULL);
        }
        return;
    }
    set_fwd(enable_napt_once() ? WIFI_AP_FWD_ON : WIFI_AP_FWD_NO_NAPT, dns);
    ESP_LOGI(TAG, "dhcp offering dns " IPSTR, IP2STR(dns));
}

wifi_ap_fwd_t wifi_ap_forwarding(esp_ip4_addr_t *dns_out)
{
    taskENTER_CRITICAL(&s_lock);
    wifi_ap_fwd_t fwd = s_started ? s_fwd : WIFI_AP_FWD_WAITING;
    if (fwd == WIFI_AP_FWD_ON || fwd == WIFI_AP_FWD_NO_NAPT) {
        *dns_out = s_fwd_dns;
    }
    taskEXIT_CRITICAL(&s_lock);
    return fwd;
}

bool wifi_ap_started(void)
{
    taskENTER_CRITICAL(&s_lock);
    bool started = s_started;
    taskEXIT_CRITICAL(&s_lock);
    return started;
}

bool wifi_ap_hidden(void)
{
    taskENTER_CRITICAL(&s_lock);
    bool hidden = s_hidden;
    taskEXIT_CRITICAL(&s_lock);
    return hidden;
}

bool wifi_ap_scale_connected(void)
{
    return wifi_ap_started() && scale_connected_except(NULL);
}

status_led_state_t wifi_ap_led_when_up(void)
{
    return wifi_ap_scale_connected() ? STATUS_LED_SCALE : STATUS_LED_UP;
}
