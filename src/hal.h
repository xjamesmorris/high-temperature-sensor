// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What a port (one kind of board) provides to the portable firmware in src/:
// a clock, the serial console, a watchdog, the OLED's I2C bus and the 1-Wire
// bus. The ports are in ports/: ports/pico on the Pico SDK, ports/arduino on
// an Arduino core.

#ifndef HT_HAL_H
#define HT_HAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "onewire.h"

#ifdef __cplusplus
extern "C" {
#endif

// For the status the "?" command prints
typedef struct {
    const char *board;      // board and chip, e.g. "pico2 rp2350-riscv"
    const char *sdk;        // what it was built with, e.g. "Pico SDK 2.3.1"
    const char *commit;     // git commit of the build, or "unknown"
    const char *ow_pin;     // the 1-Wire data pin, e.g. "GP19"
} hal_info_t;

extern const hal_info_t hal_info;

// ---- time ----

// Microseconds since boot
uint64_t hal_time_us(void);

void hal_sleep_ms(uint32_t ms);

// ---- console ----
// printf() and putchar() write to it, on USB and on a UART.

// Start the console. This may wait a few seconds for a USB host to connect,
// so the banner isn't lost.
void hal_console_init(void);

// The next character typed, or -1 if there is none. Doesn't block.
int hal_console_getchar(void);

// Send anything printf() has buffered
void hal_console_flush(void);

// ---- watchdog ----

// The last reboot was the watchdog firing
bool hal_watchdog_caused_reboot(void);

// Reboot unless hal_watchdog_feed() is called at least every ms
// milliseconds. A port may round ms down to a timeout its hardware has.
void hal_watchdog_enable(uint32_t ms);

void hal_watchdog_feed(void);

// ---- I2C, for the OLED ----

// Set up the I2C bus at baud Hz, with the pins' internal pull-ups on
void hal_i2c_init(uint32_t baud);

// Write len bytes to the device at 7-bit address addr, in one transfer.
// Returns false if it didn't acknowledge, or on a bus error or timeout. Must
// not wait without limit, e.g. on a bus whose SCL is held low.
bool hal_i2c_write(uint8_t addr, const uint8_t *src, size_t len);

// The most bytes hal_i2c_write() can send in one transfer
size_t hal_i2c_max_write(void);

// ---- 1-Wire ----

// Set up the 1-Wire bus. Returns NULL if it couldn't be.
onewire_t *hal_onewire_init(void);

// ---- errors ----

// Report a fatal error on the console and stop, with the watchdog off so
// the board stays stopped
void hal_panic(const char *msg) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif

#endif
