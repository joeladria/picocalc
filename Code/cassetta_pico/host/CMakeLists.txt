# Host build: unit tests for the portable core, and a terminal simulator.
#   cmake -S host -B build-host && cmake --build build-host && ctest --test-dir build-host
cmake_minimum_required(VERSION 3.13)
project(cassetta_pico_host C)
set(CMAKE_C_STANDARD 11)

set(ROOT ${CMAKE_CURRENT_LIST_DIR}/..)
set(CORE_SOURCES
    ${ROOT}/core/json_stream.c
    ${ROOT}/core/http_resp.c
    ${ROOT}/core/netbox.c
    ${ROOT}/core/settings.c
    ${ROOT}/core/term.c
    ${ROOT}/core/ui.c
)
add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -D_GNU_SOURCE)
if(NOT CMAKE_BUILD_TYPE)
    add_compile_options(-g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

add_library(cassetta_core STATIC ${CORE_SOURCES})
target_include_directories(cassetta_core PUBLIC ${ROOT}/core)

add_executable(test_core
    ${ROOT}/tests/test_main.c
    ${ROOT}/tests/fixtures.c
    ${ROOT}/tests/fake_platform.c
)
target_include_directories(test_core PRIVATE ${ROOT}/tests)
target_link_libraries(test_core cassetta_core)

enable_testing()
add_test(NAME core COMMAND test_core ${ROOT}/tests/fixtures/4.7.6)

find_package(OpenSSL)
if(OPENSSL_FOUND)
    add_executable(cassetta_sim ${CMAKE_CURRENT_LIST_DIR}/sim.c)
    target_link_libraries(cassetta_sim cassetta_core OpenSSL::SSL OpenSSL::Crypto)
endif()
