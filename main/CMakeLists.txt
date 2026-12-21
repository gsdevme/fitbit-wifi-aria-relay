# Application entry point: validates the site config at boot, joins the
# upstream Wi-Fi, runs the scale-only access point and drives the status LED.
idf_component_register(SRCS "main.c" "status_led.c" "wifi_sta.c" "wifi_ap.c"
                       INCLUDE_DIRS "."
                       REQUIRES nvs_flash esp_app_format esp_hw_support log site_config backoff allowlist subnet
                                esp_driver_gpio esp_timer esp_wifi esp_netif esp_event lwip)
