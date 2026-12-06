// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Board support (hal.h) for the Raspberry Pi Pico 2 on the Pico SDK:
//   - 1-Wire on OW_GPIO, driven by PIO
//   - the OLED on the board's default I2C pins (GP4 SDA, GP5 SCL)
//   - the console on USB and UART0 (GP0 TX, GP1 RX), set up in CMakeLists.txt

#include <stdint.h>
#include "pico/stdlib.h"
#include "pico/binary_info.h"
#include "hardware/i2c.h"
#include "hardware/watchdog.h"
#include "build_info.h"
#include "hal.h"
#include "onewire_pio.h"
#include "ssd1306.h"

// GPIO for the CT1780 1-Wire data line (the Gravity board's "D" pin):
// GP19 is physical pin 25
#ifndef OW_GPIO
#define OW_GPIO 19
#endif

// Stops a stuck I2C bus from hanging the program
#define I2C_TIMEOUT_PER_CHAR_US 1000

#define STR_(x) #x
#define STR(x) STR_(x)

bi_decl(bi_1pin_with_name(OW_GPIO, "CT1780 1-Wire data"));
#if defined(PICO_DEFAULT_I2C_SDA_PIN) && defined(PICO_DEFAULT_I2C_SCL_PIN)
bi_decl(bi_2pins_with_func(PICO_DEFAULT_I2C_SDA_PIN, PICO_DEFAULT_I2C_SCL_PIN, GPIO_FUNC_I2C));
#endif
// The commit this was built from, and which display it is for, as
// "picotool info" shows them
bi_decl(bi_program_build_attribute("commit " HT_BUILD_COMMIT));
#if SSD1306_HEIGHT == 64
bi_decl(bi_program_feature("128x64 SSD1306 OLED"));
#else
bi_decl(bi_program_feature("128x32 SSD1306 OLED"));
#endif

const hal_info_t hal_info = {
    .board = PICO_BOARD " " PICO_PLATFORM_STRING,
    .sdk = "Pico SDK " PICO_SDK_VERSION_STRING,
    .commit = HT_BUILD_COMMIT,
    .ow_pin = "GP" STR(OW_GPIO),
};

// ---- time ----

uint64_t hal_time_us(void) {
    return time_us_64();
}

void hal_sleep_ms(uint32_t ms) {
    sleep_ms(ms);
}

// ---- console ----

void hal_console_init(void) {
    // Waits up to PICO_STDIO_USB_CONNECT_WAIT_TIMEOUT_MS for a USB host
    stdio_init_all();
}

int hal_console_getchar(void) {
    int c = getchar_timeout_us(0);
    return c == PICO_ERROR_TIMEOUT ? -1 : c;
}

void hal_console_flush(void) {
    stdio_flush();
}

// ---- watchdog ----

bool hal_watchdog_caused_reboot(void) {
    return watchdog_enable_caused_reboot();
}

void hal_watchdog_enable(uint32_t ms) {
    // Paused while halted in a debugger
    watchdog_enable(ms, true);
}

void hal_watchdog_feed(void) {
    watchdog_update();
}

// ---- I2C ----

#if defined(i2c_default) && defined(PICO_DEFAULT_I2C_SDA_PIN) && defined(PICO_DEFAULT_I2C_SCL_PIN)

void hal_i2c_init(uint32_t baud) {
    i2c_init(i2c_default, baud);
    gpio_set_function(PICO_DEFAULT_I2C_SDA_PIN, GPIO_FUNC_I2C);
    gpio_set_function(PICO_DEFAULT_I2C_SCL_PIN, GPIO_FUNC_I2C);
    gpio_pull_up(PICO_DEFAULT_I2C_SDA_PIN);
    gpio_pull_up(PICO_DEFAULT_I2C_SCL_PIN);
}

bool hal_i2c_write(uint8_t addr, const uint8_t *src, size_t len) {
    int n = i2c_write_timeout_per_char_us(i2c_default, addr, src, len, false, I2C_TIMEOUT_PER_CHAR_US);
    return n == (int)len;
}

#else

// A board without default I2C pins: no OLED
void hal_i2c_init(uint32_t baud) {
    (void)baud;
}

bool hal_i2c_write(uint8_t addr, const uint8_t *src, size_t len) {
    (void)addr;
    (void)src;
    (void)len;
    return false;
}

#endif

size_t hal_i2c_max_write(void) {
    return SIZE_MAX;
}

// ---- 1-Wire ----

onewire_t *hal_onewire_init(void) {
    return onewire_pio_init(pio0, OW_GPIO);
}

// ---- errors ----

// Stops for good: the watchdog is turned off
void hal_panic(const char *msg) {
    watchdog_disable();
    panic("%s", msg);
}
