// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Host-test stand-in for the Pico SDK's pico/stdlib.h: just what ht-sensor
// uses. The implementations are in test/fake_sdk.c.
#ifndef FAKE_PICO_STDLIB_H
#define FAKE_PICO_STDLIB_H

#include "pico/types.h"
#include "hardware/gpio.h"

// Same values as the SDK's pico/error.h
#define PICO_ERROR_GENERIC (-1)
#define PICO_ERROR_TIMEOUT (-2)

// What the SDK's build defines on the compiler command line, or in
// pico/version.h
#define PICO_BOARD "pico2"
#define PICO_PLATFORM_STRING "rp2350-riscv"
#define PICO_SDK_VERSION_STRING "2.3.1"

// The pico2 board's default I2C pins
#define PICO_DEFAULT_I2C 0
#define PICO_DEFAULT_I2C_SDA_PIN 4
#define PICO_DEFAULT_I2C_SCL_PIN 5

uint64_t time_us_64(void);
void sleep_ms(uint32_t ms);
void sleep_until(absolute_time_t t);
static inline absolute_time_t from_us_since_boot(uint64_t us) {
    return us;
}

bool stdio_init_all(void);
int getchar_timeout_us(uint32_t timeout_us);
void stdio_flush(void);

void panic(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));

#endif
