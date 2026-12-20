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
