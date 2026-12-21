# Cassetta for PicoCalc — device firmware for a Raspberry Pi Pico 2 W in a PicoCalc.
#
#   export PICO_SDK_PATH=/path/to/pico-sdk   # 2.1 or later, with submodules (cyw43-driver, lwip, mbedtls)
#   cmake -S . -B build && cmake --build build
#   → build/cassetta_pico.uf2
#
# Host tests and the terminal simulator build separately: see host/CMakeLists.txt.
cmake_minimum_required(VERSION 3.13)

set(PICO_BOARD pico2_w CACHE STRING "Board type")
set(PICO_PLATFORM rp2350-arm-s CACHE STRING "Platform")

include(${CMAKE_CURRENT_LIST_DIR}/pico_sdk_import.cmake)

project(cassetta_pico C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

# PicoCalc drivers shared with the vendor examples (screen, keyboard + battery)
set(PICOCALC_DRIVERS ${CMAKE_CURRENT_LIST_DIR}/../picocalc_helloworld)
add_subdirectory(${PICOCALC_DRIVERS}/i2ckbd i2ckbd)
add_subdirectory(${PICOCALC_DRIVERS}/lcdspi lcdspi)

add_executable(cassetta_pico
    core/json_stream.c
    core/http_resp.c
    core/netbox.c
    core/settings.c
    core/term.c
    core/ui.c
    pico/main.c
    pico/display.c
    pico/net.c
    pico/store.c
)

target_include_directories(cassetta_pico PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/core
    ${CMAKE_CURRENT_LIST_DIR}/pico   # lwipopts.h, mbedtls_config.h
)

target_compile_definitions(cassetta_pico PRIVATE
    CYW43_LWIP=1
    PICO_STACK_SIZE=0x1000          # all of SCRATCH_Y; core 1 (unused) has SCRATCH_X below it
)
target_compile_options(cassetta_pico PRIVATE -Wall -Wno-unused-parameter -Wno-format-truncation)

target_link_libraries(cassetta_pico
    pico_stdlib
    pico_multicore           # lcdspi includes it
    pico_flash
    hardware_flash
    hardware_spi
    hardware_i2c
    pico_cyw43_arch_lwip_poll
    pico_lwip_mbedtls
    pico_mbedtls
    i2ckbd
    lcdspi
)

# The PicoCalc routes the Pico's UART0 to its USB-C port
pico_enable_stdio_usb(cassetta_pico 0)
pico_enable_stdio_uart(cassetta_pico 1)

pico_add_extra_outputs(cassetta_pico)
