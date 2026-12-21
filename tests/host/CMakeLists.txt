# Host unit tests for the firmware's pure-C components.
#
# Builds the ESP-IDF-free sources with the host compiler and runs them under
# Unity (fetched at configure time). Run from the repository root:
#
#   cmake -S tests/host -B build/host
#   cmake --build build/host
#   ctest --test-dir build/host --output-on-failure

cmake_minimum_required(VERSION 3.16)
project(aria_relay_host_tests C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

include(FetchContent)
FetchContent_Declare(
    unity
    GIT_REPOSITORY https://github.com/ThrowTheSwitch/Unity.git
    GIT_TAG b6763fbd9cedfacaa89e2ad9fd00d615a234e355 # v2.7.0
)
FetchContent_MakeAvailable(unity)

set(COMPONENTS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../components)

add_executable(test_site_config
    test_site_config.c
    ${COMPONENTS_DIR}/site_config/site_config.c
)
target_include_directories(test_site_config PRIVATE ${COMPONENTS_DIR}/site_config/include)
target_compile_options(test_site_config PRIVATE -Wall -Wextra -Werror)
target_link_libraries(test_site_config PRIVATE unity)

add_executable(test_backoff
    test_backoff.c
    ${COMPONENTS_DIR}/backoff/backoff.c
)
target_include_directories(test_backoff PRIVATE ${COMPONENTS_DIR}/backoff/include)
target_compile_options(test_backoff PRIVATE -Wall -Wextra -Werror)
target_link_libraries(test_backoff PRIVATE unity)

add_executable(test_allowlist
    test_allowlist.c
    ${COMPONENTS_DIR}/allowlist/allowlist.c
)
target_include_directories(test_allowlist PRIVATE
    ${COMPONENTS_DIR}/allowlist/include
    ${COMPONENTS_DIR}/site_config/include
)
target_compile_options(test_allowlist PRIVATE -Wall -Wextra -Werror)
target_link_libraries(test_allowlist PRIVATE unity)

add_executable(test_subnet
    test_subnet.c
    ${COMPONENTS_DIR}/subnet/subnet.c
)
target_include_directories(test_subnet PRIVATE ${COMPONENTS_DIR}/subnet/include)
target_compile_options(test_subnet PRIVATE -Wall -Wextra -Werror)
target_link_libraries(test_subnet PRIVATE unity)

add_executable(test_fwd_filter
    test_fwd_filter.c
    ${COMPONENTS_DIR}/fwd_filter/fwd_filter.c
    ${COMPONENTS_DIR}/subnet/subnet.c
)
target_include_directories(test_fwd_filter PRIVATE
    ${COMPONENTS_DIR}/fwd_filter/include
    ${COMPONENTS_DIR}/subnet/include
)
target_compile_options(test_fwd_filter PRIVATE -Wall -Wextra -Werror)
target_link_libraries(test_fwd_filter PRIVATE unity)

enable_testing()
add_test(NAME test_site_config COMMAND test_site_config)
add_test(NAME test_backoff COMMAND test_backoff)
add_test(NAME test_allowlist COMMAND test_allowlist)
add_test(NAME test_subnet COMMAND test_subnet)
add_test(NAME test_fwd_filter COMMAND test_fwd_filter)
