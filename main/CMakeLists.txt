# Application entry point: validates the site config at boot, joins the
# upstream Wi-Fi, runs the scale-only access point, drives the status LED and
# provides the lwIP hook that drops routed inbound traffic to the AP subnet.
idf_component_register(SRCS "main.c" "status_led.c" "wifi_sta.c" "wifi_ap.c" "relay_lwip_hooks.c"
                       INCLUDE_DIRS "."
                       REQUIRES nvs_flash esp_app_format esp_hw_support log site_config backoff allowlist subnet
                                fwd_filter
                                esp_driver_gpio esp_timer esp_wifi esp_netif esp_event lwip)

# Only lwIP (linked after main) calls the hook, so ask the linker to keep it.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u relay_ip4_input_hook")
