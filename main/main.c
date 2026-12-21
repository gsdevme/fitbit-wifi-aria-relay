/**
 * @file main.c
 * @brief aria-relay firmware entry point.
 *
 * Boots, reports the firmware version, validates the site config flashed to
 * the `site` partition and, when it is valid, joins the upstream Wi-Fi
 * network (see wifi_sta.h) and runs the scale-only access point (see
 * wifi_ap.h). The one-line config outcome, followed by the upstream link
 * state and the access point state once Wi-Fi has started, is logged at boot
 * and again every 10 seconds, so a serial monitor opened late still sees it.
 * A missing or invalid config, a Wi-Fi or AP start failure, or a failure to
 * initialise the default `nvs` partition, is logged and never aborts: no
 * crash and no reboot loop. An AP failure leaves upstream running, and the
 * status then reports `AP not started` after the upstream line. The status
 * LED is initialised first and stays off unless Wi-Fi starts.
 */

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "site_config.h"
#include "site_config_nvs.h"
#include "status_led.h"
#include "wifi_ap.h"
#include "wifi_sta.h"

static const char *TAG = "aria-relay";

#define STATUS_INTERVAL_MS 10000

/**
 * @brief Initialise the default `nvs` partition used by ESP-IDF itself.
 *
 * Erases and retries only that partition when it is full or from a newer
 * NVS version, the standard ESP-IDF pattern. The `site` partition is never
 * touched here. A failure is logged and boot carries on, since site-config
 * validation does not need the default partition.
 */
static void init_default_nvs(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        e = nvs_flash_erase();
        if (e == ESP_OK) {
            e = nvs_flash_init();
        }
    }
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "default nvs init failed: %s", esp_err_to_name(e));
    }
}

/**
 * @brief Log a validated site config without revealing the passphrase.
 *
 * @param cfg The config returned by site_config_load().
 */
static void log_site_config(const site_config_t *cfg)
{
    ESP_LOGI(TAG, "wifi_ssid: %s", cfg->wifi_ssid);
    ESP_LOGI(TAG, "wifi_pass: %u chars", (unsigned)strlen(cfg->wifi_pass));
    if (cfg->bssid_set) {
        ESP_LOGI(TAG, "bssid: " MACSTR, MAC2STR(cfg->bssid.b));
    } else {
        ESP_LOGI(TAG, "bssid: not pinned");
    }
    for (size_t i = 0; i < cfg->allow_count; i++) {
        ESP_LOGI(TAG, "allow_macs[%u]: " MACSTR, (unsigned)i, MAC2STR(cfg->allow[i].b));
    }
    ESP_LOGI(TAG, "tx_power: %d", cfg->tx_power);
    ESP_LOGI(TAG, "ap_hidden: %d", cfg->ap_hidden);
}

/**
 * @brief Log the one-line site-config outcome.
 *
 * @param e         The site_config_load() result.
 * @param parse_err The parse result; used only when @p e is ESP_OK.
 */
static void log_status(esp_err_t e, site_config_err_t parse_err)
{
    if (e == ESP_ERR_NOT_FOUND || e == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGE(TAG, "site config missing: %s (flash a site NVS image at 0x10000)", esp_err_to_name(e));
    } else if (e != ESP_OK) {
        ESP_LOGE(TAG, "site config unreadable: %s (regenerate and re-flash the site NVS image at 0x10000)", esp_err_to_name(e));
    } else if (parse_err != SITE_CONFIG_OK) {
        ESP_LOGE(TAG, "site config invalid: %s", site_config_err_str(parse_err));
    } else {
        ESP_LOGI(TAG, "site config ok");
        return;
    }
    ESP_LOGE(TAG, "AP not started");
}

/**
 * @brief Log the upstream link state: connecting, or up with IP and DNS (`none` when
 * the DHCP lease carried no DNS server).
 */
static void log_upstream(void)
{
    esp_ip4_addr_t ip;
    if (!wifi_sta_ip(&ip)) {
        ESP_LOGI(TAG, "upstream connecting");
        return;
    }
    esp_ip4_addr_t dns = {0};
    if (wifi_sta_upstream_dns(&dns)) {
        ESP_LOGI(TAG, "upstream up: ip " IPSTR " dns " IPSTR, IP2STR(&ip), IP2STR(&dns));
    } else {
        ESP_LOGI(TAG, "upstream up: ip " IPSTR " dns none", IP2STR(&ip));
    }
}

/**
 * @brief Log the access point state, or an error when Wi-Fi started but the
 * access point did not.
 *
 * The line is `ap up: hidden <0|1>, tx_power <N>, <forwarding>, scale
 * connected|absent`, where N is the driver's current TX power cap in
 * 0.25 dBm units, or `?` if it cannot be read, and <forwarding> is
 * `dns <ip>` (the DNS server the AP's DHCP offers), `dns <ip>, napt off`
 * (DHCP offers that DNS server but NAPT failed to enable, so nothing is
 * forwarded until a later lease retries it), `dns waiting` (DHCP held until
 * an upstream lease with a DNS server) or `forwarding off (overlap)` (the
 * upstream network overlaps the AP subnet).
 */
static void log_ap(void)
{
    if (!wifi_ap_started()) {
        ESP_LOGE(TAG, "AP not started");
        return;
    }
    int hidden = wifi_ap_hidden() ? 1 : 0;
    const char *scale = wifi_ap_scale_connected() ? "connected" : "absent";

    char power_str[8] = "?";
    int8_t power;
    if (wifi_ap_tx_power(&power)) {
        snprintf(power_str, sizeof power_str, "%d", (int)power);
    }

    char fwd_str[48];
    esp_ip4_addr_t dns;
    switch (wifi_ap_forwarding(&dns)) {
    case WIFI_AP_FWD_ON:
        snprintf(fwd_str, sizeof fwd_str, "dns " IPSTR, IP2STR(&dns));
        break;
    case WIFI_AP_FWD_NO_NAPT:
        snprintf(fwd_str, sizeof fwd_str, "dns " IPSTR ", napt off", IP2STR(&dns));
        break;
    case WIFI_AP_FWD_OVERLAP:
        snprintf(fwd_str, sizeof fwd_str, "forwarding off (overlap)");
        break;
    default:
        snprintf(fwd_str, sizeof fwd_str, "dns waiting");
        break;
    }

    ESP_LOGI(TAG, "ap up: hidden %d, tx_power %s, %s, scale %s", hidden, power_str, fwd_str, scale);
}

void app_main(void)
{
    status_led_init();
    status_led_set(STATUS_LED_OFF);
    init_default_nvs();
    ESP_LOGI(TAG, "aria-relay %s", esp_app_get_description()->version);

    site_config_t cfg;
    site_config_err_t parse_err = SITE_CONFIG_OK;
    bool wifi_started = false;
    esp_err_t e = site_config_load(&cfg, &parse_err);
    if (e == ESP_OK && parse_err == SITE_CONFIG_OK) {
        log_site_config(&cfg);
        wifi_started = wifi_sta_start(&cfg) == ESP_OK;
    }

    for (;;) {
        log_status(e, parse_err);
        if (wifi_started) {
            log_upstream();
            log_ap();
        } else if (e == ESP_OK && parse_err == SITE_CONFIG_OK) {
            ESP_LOGE(TAG, "upstream not started");
            ESP_LOGE(TAG, "AP not started");
        }
        vTaskDelay(pdMS_TO_TICKS(STATUS_INTERVAL_MS));
    }
}
