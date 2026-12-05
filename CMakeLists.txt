# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion RISCV_PICO_2_3_1_0)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
set(PICO_BOARD pico2 CACHE STRING "Board type")

cmake_minimum_required(VERSION 3.13)

# Pull in SDK (must be before project)
include(pico_sdk_import.cmake)

# The version is in src/version.h, shared with the other ports
file(STRINGS src/version.h HT_VERSION_LINE REGEX "define HT_SENSOR_VERSION ")
string(REGEX REPLACE ".*\"(.*)\".*" "\\1" HT_VERSION "${HT_VERSION_LINE}")

project(ht_sensor VERSION ${HT_VERSION} LANGUAGES C CXX ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

# Wait up to 3 s at boot for a USB serial host to connect, so the startup
# banner isn't lost. Boot carries on without one (e.g. on a USB power brick).
set(PICO_STDIO_USB_CONNECT_WAIT_TIMEOUT_MS 3000)

# OLED height in pixels: 32 for a 128x32 display such as the Adafruit PiOLED,
# 64 for a 128x64 one such as the Elegoo 0.96" I2C OLED. Change it here, or
# configure with -DOLED_HEIGHT=64.
if(NOT DEFINED OLED_HEIGHT)
    set(OLED_HEIGHT 32)
endif()
if(NOT OLED_HEIGHT MATCHES "^(32|64)$")
    message(FATAL_ERROR "OLED_HEIGHT must be 32 or 64, not '${OLED_HEIGHT}'")
endif()

pico_sdk_init()

add_subdirectory(lib/onewire_library)

# The portable firmware (src/) and the Pico board support (ports/pico/)
set(HT_SOURCES
    src/app.c
    src/ct1780.c
    src/ssd1306.c
    ports/pico/main.c
    ports/pico/hal_pico.c
    ports/pico/onewire_pio.c
    )
add_executable(ht-sensor ${HT_SOURCES})
target_include_directories(ht-sensor PRIVATE src ports/pico)

# Extra warnings for our own sources only (not the SDK or copied library)
set_source_files_properties(${HT_SOURCES} PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra")

target_compile_definitions(ht-sensor PRIVATE
    SSD1306_HEIGHT=${OLED_HEIGHT}
    # Don't reboot into BOOTSEL when a host opens the USB serial port at 1200
    # baud (easy to trigger by accident). picotool's reset over its vendor
    # interface stays enabled, so "picotool load -f" still works.
    PICO_ENABLE_USB_RESET_VIA_BAUD_RATE=0
    )

target_link_libraries(ht-sensor
    pico_stdlib
    hardware_i2c
    hardware_pio
    hardware_watchdog
    onewire_library
    )

# build_info.h names the git commit, for the "?" command and picotool info.
# It is regenerated on every build, so it can't go stale.
set(BUILD_INFO_H ${CMAKE_CURRENT_BINARY_DIR}/build_info/build_info.h)
add_custom_target(ht_build_info
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DOUT=${BUILD_INFO_H}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/build_info.cmake
    BYPRODUCTS ${BUILD_INFO_H}
    VERBATIM)
add_dependencies(ht-sensor ht_build_info)
target_include_directories(ht-sensor PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/build_info)

pico_set_program_name(ht-sensor "ht-sensor")
pico_set_program_description(ht-sensor "High-temperature probe display and serial logger (DFRobot Gravity CT1780 K-type thermocouple)")
pico_set_program_version(ht-sensor "${PROJECT_VERSION}")

# serial console over both USB (CDC) and UART (GP0/GP1)
pico_enable_stdio_usb(ht-sensor 1)
pico_enable_stdio_uart(ht-sensor 1)

# create map/bin/hex/uf2 files
pico_add_extra_outputs(ht-sensor)
