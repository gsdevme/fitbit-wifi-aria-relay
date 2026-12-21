/**
 * @file wifi_sta.c
 * @brief Upstream Wi-Fi station: join, reconnect with backoff, DNS capture.
 *
 * The driver runs in APSTA mode: wifi_sta_start() also configures the scale
 * access point (wifi_ap.c) before starting Wi-Fi, then applies its TX power
 * cap, and re-applies it on every association and got-IP in case joining
 * upstream replaced it. If the access point cannot be configured, the mode
 * goes back to STA and the station starts upstream-only.
 *
 * Event flow:
 * - WIFI_EVENT_STA_START: connect immediately.
 * - WIFI_EVENT_STA_DISCONNECTED (also raised by a failed join): mark the
 *   station unassociated, clear the IP and arm a one-shot esp_timer for the
 *   next backoff delay. The timer callback posts WIFI_STA_EVENT_RETRY, whose
 *   handler calls esp_wifi_connect().
 * - A connect call that fails outright raises no disconnect event, so it
 *   arms the retry timer for the next backoff delay itself; the loop never
 *   stalls.
 * - A retry stays pending from arming until its RETRY event is handled or it
 *   is cancelled. A disconnect or failed connect that finds a retry pending
 *   leaves it as is, so duplicate events never advance the backoff twice.
 *   Each arming gets a new generation, carried by its RETRY event; a RETRY
 *   whose generation is stale, or that arrives with no retry pending, is
 *   dropped.
 * - WIFI_EVENT_STA_CONNECTED: mark the station associated and cancel any
 *   pending retry, so a stale retry cannot break a join that is waiting for
 *   DHCP, and re-check the TX power cap. RETRY events are dropped while
 *   associated.
 * - IP_EVENT_STA_GOT_IP: cancel any pending retry, reset the backoff,
 *   re-check the TX power cap, record the IP and the lease's main DNS server
 *   (the previous lease's DNS is cleared first), mark the link up, then hand
 *   the lease and DNS server to wifi_ap_on_upstream_up() to start or refresh
 *   forwarding (DHCP DNS offer, NAPT, overlap check). The LED shows the scale
 *   pattern if the scale is associated with the access point, solid
 *   otherwise.
 * - IP_EVENT_STA_LOST_IP: an IP lease expired, or the station stayed
 *   disconnected past the IP-lost interval: clear the IP, go back to
 *   connecting. No reconnect is forced; a disconnect already has a retry
 *   scheduled, and while associated the driver keeps trying DHCP.
 *
 * The link state, IP and DNS are written from the default event loop task and
 * read from other tasks, so every access goes through a portMUX critical
 * section and a reader never sees a torn address. Wi-Fi config storage is
 * RAM only and the driver's NVS use is disabled (nvs_enable = 0): the site
 * config is the single source of truth, the passphrase is never persisted
 * and Wi-Fi does not depend on the default `nvs` partition. The backoff
 * schedule is touched only from the event loop task, which is why the timer
 * callback posts an event instead of connecting itself. The association,
 * retry-pending and generation fields are written only from the event loop
 * task; the timer callback only reads the generation, a single aligned word.
 * Failures are logged and never abort.
 */

#include "wifi_sta.h"

#include <stdint.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"

#include "backoff.h"
#include "status_led.h"
#include "wifi_ap.h"

static const char *TAG = "wifi_sta";

#define RETRY_POST_FALLBACK_US (1000 * 1000)

ESP_EVENT_DEFINE_BASE(WIFI_STA_EVENT);

/** @brief Private events posted to the default loop by this module. */
enum {
    WIFI_STA_EVENT_RETRY, /**< Retry timer expired: attempt to join. */
};

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static wifi_sta_state_t s_state = WIFI_STA_STOPPED;
static esp_ip4_addr_t s_ip;
static esp_ip4_addr_t s_dns;
static bool s_dns_set;

static esp_netif_t *s_netif;
static esp_timer_handle_t s_retry_timer;
static backoff_t s_backoff;
static bool s_associated;
static bool s_retry_pending;
static volatile uint32_t s_retry_gen;

/**
 * @brief Set the link state and, when leaving UP, forget the IP.
 *
 * @param state The new state.
 */
static void set_state(wifi_sta_state_t state)
{
    taskENTER_CRITICAL(&s_lock);
    s_state = state;
    if (state != WIFI_STA_UP) {
        s_ip.addr = 0;
    }
    taskEXIT_CRITICAL(&s_lock);
}

/**
 * @brief Arm the one-shot retry timer under a new generation.
 *
 * Replaces any pending expiry. The retry is marked pending only when the
 * timer starts, so a failed start does not block the next disconnect from
 * scheduling one.
 *
 * @param delay_ms Delay before the next join attempt.
 */
static void arm_retry(uint32_t delay_ms)
{
    esp_timer_stop(s_retry_timer);
    s_retry_gen++;
    esp_err_t e = esp_timer_start_once(s_retry_timer, (uint64_t)delay_ms * 1000);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "retry timer start failed: %s", esp_err_to_name(e));
        s_retry_pending = false;
        return;
    }
    s_retry_pending = true;
}

/**
 * @brief Stop the retry timer and drop any RETRY event already queued.
 */
static void cancel_retry(void)
{
    esp_err_t e = esp_timer_stop(s_retry_timer);
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "retry timer stop failed: %s", esp_err_to_name(e));
    }
    s_retry_pending = false;
}

/**
 * @brief Ask the driver to join; on an immediate error, schedule a retry.
 *
 * Runs on the event loop task only, since it advances the backoff.
 *
 * @param why Short context for the error log.
 */
static void connect_or_retry(const char *why)
{
    esp_err_t e = esp_wifi_connect();
    if (e != ESP_OK) {
        if (s_retry_pending) {
            ESP_LOGD(TAG, "esp_wifi_connect (%s) failed: %s, retry already pending", why, esp_err_to_name(e));
            return;
        }
        uint32_t delay = backoff_next_ms(&s_backoff);
        ESP_LOGE(TAG, "esp_wifi_connect (%s) failed: %s, retry in %u ms", why, esp_err_to_name(e), (unsigned)delay);
        arm_retry(delay);
    }
}

/**
 * @brief esp_timer callback: hand the retry to the event loop task.
 *
 * The event carries the generation the timer was armed under. If the event
 * cannot be posted, the timer is re-armed with a short fixed delay so the
 * retry is never lost.
 *
 * @param arg Unused.
 */
static void retry_cb(void *arg)
{
    (void)arg;
    uint32_t gen = s_retry_gen;
    esp_err_t e = esp_event_post(WIFI_STA_EVENT, WIFI_STA_EVENT_RETRY, &gen, sizeof gen, 0);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "retry event post failed: %s", esp_err_to_name(e));
        e = esp_timer_start_once(s_retry_timer, RETRY_POST_FALLBACK_US);
        if (e != ESP_OK) {
            ESP_LOGE(TAG, "retry timer start failed: %s", esp_err_to_name(e));
        }
    }
}

/**
 * @brief Handle a retry timer expiry: join unless the retry is stale.
 *
 * @param gen The generation the expired timer was armed under.
 */
static void on_retry(uint32_t gen)
{
    if (!s_retry_pending || gen != s_retry_gen) {
        ESP_LOGD(TAG, "stale retry dropped");
        return;
    }
    s_retry_pending = false;
    if (s_associated || wifi_sta_state() == WIFI_STA_UP) {
        return;
    }
    connect_or_retry("retry");
}

/**
 * @brief Handle association: cancel any pending retry while DHCP runs.
 *
 * Also re-applies the TX power cap if joining replaced it.
 */
static void on_connected(void)
{
    s_associated = true;
    cancel_retry();
    wifi_ap_enforce_tx_power();
    ESP_LOGD(TAG, "upstream associated, waiting for dhcp");
}

/**
 * @brief Handle a disconnect or failed join: schedule the next attempt.
 *
 * @param ev The disconnect event data.
 */
static void on_disconnected(const wifi_event_sta_disconnected_t *ev)
{
    s_associated = false;
    set_state(WIFI_STA_CONNECTING);
    status_led_set(STATUS_LED_CONNECTING);
    if (s_retry_pending) {
        ESP_LOGD(TAG, "upstream disconnected (reason %d), retry already pending", (int)ev->reason);
        return;
    }
    uint32_t delay = backoff_next_ms(&s_backoff);
    ESP_LOGW(TAG, "upstream disconnected (reason %d), retry in %u ms", (int)ev->reason, (unsigned)delay);
    arm_retry(delay);
}

/**
 * @brief Handle a DHCP lease: record IP and DNS, mark the link up.
 *
 * Cancels any pending retry, which a failed connect call or a late duplicate
 * disconnect may have armed while the join was in flight, re-applies the TX
 * power cap if joining replaced it, and hands the lease's network and DNS
 * server to wifi_ap_on_upstream_up() to start or refresh forwarding.
 *
 * @param ev The got-IP event data.
 */
static void on_got_ip(const ip_event_got_ip_t *ev)
{
    s_associated = true;
    cancel_retry();
    backoff_reset(&s_backoff);
    wifi_ap_enforce_tx_power();

    esp_netif_dns_info_t dns = {0};
    esp_err_t e = esp_netif_get_dns_info(s_netif, ESP_NETIF_DNS_MAIN, &dns);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "esp_netif_get_dns_info failed: %s", esp_err_to_name(e));
    }

    esp_ip4_addr_t ip = ev->ip_info.ip;
    esp_ip4_addr_t dns_ip;
    bool dns_set;
    taskENTER_CRITICAL(&s_lock);
    s_dns_set = false;
    if (e == ESP_OK && dns.ip.u_addr.ip4.addr != 0) {
        s_dns = dns.ip.u_addr.ip4;
        s_dns_set = true;
    }
    s_ip = ip;
    s_state = WIFI_STA_UP;
    dns_ip = s_dns;
    dns_set = s_dns_set;
    taskEXIT_CRITICAL(&s_lock);

    status_led_set(wifi_ap_led_when_up());
    if (dns_set) {
        ESP_LOGI(TAG, "upstream up: ip " IPSTR " dns " IPSTR, IP2STR(&ip), IP2STR(&dns_ip));
    } else {
        ESP_LOGI(TAG, "upstream up: ip " IPSTR " dns none", IP2STR(&ip));
    }
    wifi_ap_on_upstream_up(&ev->ip_info, dns_set ? &dns_ip : NULL);
}

/**
 * @brief Handle loss of the IP address.
 *
 * Raised when an IP lease expires, or when the station stays disconnected
 * past the IP-lost interval. Clears the IP and returns to connecting without
 * forcing a reconnect: after a disconnect a retry is already scheduled, and
 * while associated the driver keeps trying DHCP.
 */
static void on_lost_ip(void)
{
    set_state(WIFI_STA_CONNECTING);
    status_led_set(STATUS_LED_CONNECTING);
    ESP_LOGW(TAG, "upstream lost ip");
}

/**
 * @brief Default event loop handler for the Wi-Fi, IP and retry events.
 *
 * A retry event that is stale, or arrives while associated or up, is
 * dropped.
 *
 * @param arg        Unused.
 * @param base       WIFI_EVENT, IP_EVENT or WIFI_STA_EVENT.
 * @param id         The event id within @p base.
 * @param event_data The event's data, typed by @p base and @p id.
 */
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *event_data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        set_state(WIFI_STA_CONNECTING);
        status_led_set(STATUS_LED_CONNECTING);
        connect_or_retry("start");
    } else if (base == WIFI_STA_EVENT && id == WIFI_STA_EVENT_RETRY) {
        on_retry(*(const uint32_t *)event_data);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        on_connected();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        on_disconnected(event_data);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        on_got_ip(event_data);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        on_lost_ip();
    }
}

/**
 * @brief Copy a NUL-terminated string into a fixed Wi-Fi config field.
 *
 * The field is zero-filled first. A string exactly as long as the field is
 * copied without a terminator, as the driver allows (32-byte SSID, 64-hex
 * PSK).
 *
 * @param dst  Destination field.
 * @param size Size of @p dst in bytes.
 * @param src  Source string.
 */
static void copy_field(uint8_t *dst, size_t size, const char *src)
{
    memset(dst, 0, size);
    memcpy(dst, src, strnlen(src, size));
}

/**
 * @brief Log a failed setup call and turn the LED off.
 *
 * @param what Name of the call that failed.
 * @param e    Its error.
 * @return @p e, so callers can return it directly.
 */
static esp_err_t fail(const char *what, esp_err_t e)
{
    ESP_LOGE(TAG, "%s failed: %s", what, esp_err_to_name(e));
    status_led_set(STATUS_LED_OFF);
    return e;
}

/**
 * @brief Configure the access point, or fall back to station-only mode.
 *
 * On failure wifi_ap_configure() has already removed any AP netif and AP
 * handler it created; this logs `AP setup failed: <err>, starting upstream
 * only` and switches the mode back to WIFI_MODE_STA, so the driver never runs
 * a half-configured soft-AP; wifi_ap_started() then stays false.
 *
 * @param cfg Validated site config.
 * @return ESP_OK if the AP is configured or the fall-back succeeded; the
 *         esp_wifi_set_mode() error (already logged) if the mode could not be
 *         switched back, in which case Wi-Fi must not start.
 */
static esp_err_t start_ap_or_fall_back(const site_config_t *cfg)
{
    esp_err_t e = wifi_ap_configure(cfg);
    if (e == ESP_OK) {
        return ESP_OK;
    }
    ESP_LOGE(TAG, "AP setup failed: %s, starting upstream only", esp_err_to_name(e));
    if ((e = esp_wifi_set_mode(WIFI_MODE_STA)) != ESP_OK) {
        return fail("esp_wifi_set_mode(STA)", e);
    }
    return ESP_OK;
}

esp_err_t wifi_sta_start(const site_config_t *cfg)
{
    esp_err_t e;

    backoff_reset(&s_backoff);

    if ((e = esp_netif_init()) != ESP_OK) {
        return fail("esp_netif_init", e);
    }
    e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        return fail("esp_event_loop_create_default", e);
    }
    s_netif = esp_netif_create_default_wifi_sta();
    if (s_netif == NULL) {
        return fail("esp_netif_create_default_wifi_sta", ESP_FAIL);
    }

    const esp_timer_create_args_t timer_args = {
        .callback = retry_cb,
        .name = "wifi_retry",
    };
    if ((e = esp_timer_create(&timer_args, &s_retry_timer)) != ESP_OK) {
        return fail("esp_timer_create", e);
    }

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    init_cfg.nvs_enable = 0;
    if ((e = esp_wifi_init(&init_cfg)) != ESP_OK) {
        return fail("esp_wifi_init", e);
    }
    if ((e = esp_wifi_set_storage(WIFI_STORAGE_RAM)) != ESP_OK) {
        return fail("esp_wifi_set_storage", e);
    }
    if ((e = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_START, on_event, NULL)) != ESP_OK) {
        return fail("register WIFI_EVENT_STA_START", e);
    }
    if ((e = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_CONNECTED, on_event, NULL)) != ESP_OK) {
        return fail("register WIFI_EVENT_STA_CONNECTED", e);
    }
    if ((e = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_event, NULL)) != ESP_OK) {
        return fail("register WIFI_EVENT_STA_DISCONNECTED", e);
    }
    if ((e = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL)) != ESP_OK) {
        return fail("register IP_EVENT_STA_GOT_IP", e);
    }
    if ((e = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, on_event, NULL)) != ESP_OK) {
        return fail("register IP_EVENT_STA_LOST_IP", e);
    }
    if ((e = esp_event_handler_register(WIFI_STA_EVENT, WIFI_STA_EVENT_RETRY, on_event, NULL)) != ESP_OK) {
        return fail("register WIFI_STA_EVENT_RETRY", e);
    }

    wifi_config_t wcfg = {0};
    copy_field(wcfg.sta.ssid, sizeof wcfg.sta.ssid, cfg->wifi_ssid);
    copy_field(wcfg.sta.password, sizeof wcfg.sta.password, cfg->wifi_pass);
    wcfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    wcfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wcfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    wcfg.sta.bssid_set = cfg->bssid_set;
    if (cfg->bssid_set) {
        memcpy(wcfg.sta.bssid, cfg->bssid.b, sizeof wcfg.sta.bssid);
    }

    if ((e = esp_wifi_set_mode(WIFI_MODE_APSTA)) != ESP_OK) {
        return fail("esp_wifi_set_mode", e);
    }
    e = esp_wifi_set_config(WIFI_IF_STA, &wcfg);
    memset(&wcfg, 0, sizeof wcfg);
    if (e != ESP_OK) {
        return fail("esp_wifi_set_config", e);
    }
    if ((e = esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N)) != ESP_OK) {
        return fail("esp_wifi_set_protocol", e);
    }
    if ((e = start_ap_or_fall_back(cfg)) != ESP_OK) {
        return e;
    }
    if ((e = esp_wifi_start()) != ESP_OK) {
        return fail("esp_wifi_start", e);
    }
    wifi_ap_on_wifi_started();
    return ESP_OK;
}

wifi_sta_state_t wifi_sta_state(void)
{
    taskENTER_CRITICAL(&s_lock);
    wifi_sta_state_t state = s_state;
    taskEXIT_CRITICAL(&s_lock);
    return state;
}

bool wifi_sta_upstream_dns(esp_ip4_addr_t *out)
{
    taskENTER_CRITICAL(&s_lock);
    bool set = s_dns_set;
    if (set) {
        *out = s_dns;
    }
    taskEXIT_CRITICAL(&s_lock);
    return set;
}

bool wifi_sta_ip(esp_ip4_addr_t *out)
{
    taskENTER_CRITICAL(&s_lock);
    bool up = s_state == WIFI_STA_UP;
    if (up) {
        *out = s_ip;
    }
    taskEXIT_CRITICAL(&s_lock);
    return up;
}
