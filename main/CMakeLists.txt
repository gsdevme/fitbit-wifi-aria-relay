# Application entry point: validates the site config at boot.
idf_component_register(SRCS "main.c"
                       INCLUDE_DIRS "."
                       REQUIRES nvs_flash esp_app_format esp_hw_support log site_config)
