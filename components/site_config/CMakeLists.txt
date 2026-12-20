# Site config component: the pure-C parser (also host tested) and the NVS
# loader that reads the raw values from the `site` partition.
idf_component_register(SRCS "site_config.c" "site_config_nvs.c"
                       INCLUDE_DIRS "include"
                       REQUIRES nvs_flash)
