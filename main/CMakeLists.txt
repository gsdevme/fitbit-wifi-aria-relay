# Application entry point: validates the site config at boot and drives the
# status LED.
idf_component_register(SRCS "main.c" "status_led.c"
                       INCLUDE_DIRS "."
                       REQUIRES nvs_flash esp_app_format esp_hw_support log site_config
                                esp_driver_gpio esp_timer)
