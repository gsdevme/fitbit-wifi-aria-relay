/**
 * @file main.c
 * @brief aria-relay firmware entry point.
 *
 * Phase 2 boots, reports the firmware version, validates the site config
 * flashed to the `site` partition and, when it is valid, joins the upstream
 * Wi-Fi network (see wifi_sta.h). The one-line config outcome, followed by
 * the upstream link state once Wi-Fi has started, is logged at boot and
 * again every 10 seconds, so a serial monitor opened late still sees it. A
 * missing or invalid config, a Wi-Fi start failure, or a failure to
 * initialise the default `nvs` partition, is logged and never aborts: no
 * crash and no reboot loop. The status LED is initialised first and stays
 * off unless Wi-Fi starts. The relay AP arrives in a later phase.
 */

#include <stdbool.h>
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
        } else if (e == ESP_OK && parse_err == SITE_CONFIG_OK) {
            ESP_LOGE(TAG, "upstream not started");
        }
        vTaskDelay(pdMS_TO_TICKS(STATUS_INTERVAL_MS));
    }
}
