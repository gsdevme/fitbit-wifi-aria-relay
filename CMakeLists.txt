# ESP-IDF project for the aria-relay firmware (ESP32-C3 Super Mini).
#
# The application version comes from version.txt, which release-please
# bumps, so the version logged at boot matches the release tag.
#
# Build with ESP-IDF v5.5.7:  idf.py set-target esp32c3 && idf.py build

cmake_minimum_required(VERSION 3.16)

file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/version.txt" PROJECT_VER LIMIT_COUNT 1)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(aria-relay)

# Inject the relay's lwIP hooks (main/relay_lwip_hooks.h) into the lwIP
# component, the way ESP-IDF documents it: ESP-IDF has no Kconfig option for
# the IPv4 hooks, and lwip_default_hooks.h includes ESP_IDF_LWIP_HOOK_FILENAME
# when it is defined. The hook drops packets routed from the upstream LAN to
# the access point subnet; the code lives in main/relay_lwip_hooks.c.
idf_component_get_property(lwip lwip COMPONENT_LIB)
target_compile_options(${lwip} PRIVATE "-I${PROJECT_DIR}/main")
target_compile_definitions(${lwip} PRIVATE "-DESP_IDF_LWIP_HOOK_FILENAME=\"relay_lwip_hooks.h\"")
