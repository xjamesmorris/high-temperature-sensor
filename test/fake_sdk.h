// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Controls for the fake Pico SDK (fake_sdk.c) that the host tests build the
// firmware sources against

#ifndef FAKE_SDK_H
#define FAKE_SDK_H

#include <setjmp.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "hardware/gpio.h"
#include "ssd1306.h"

// Put everything back as at power-on, apart from the 1-Wire bus (owsim_clear)
void fake_reset(void);

// ---- time ----
// The clock only moves when the firmware sleeps
extern uint64_t fake_time_us;

// ---- console ----
// Queue characters for getchar_timeout_us()
void fake_console_input(const char *s);
size_t fake_console_pending(void);

// ---- GPIO and PIO ----
extern bool fake_gpio_pulled_up[FAKE_NUM_GPIOS];
extern bool fake_pio_full;          // no room for the 1-Wire program

// ---- I2C: an SSD1306 at 0x3C, the size the firmware is built for ----
#define FAKE_OLED_FRAME_LEN (SSD1306_WIDTH * SSD1306_HEIGHT / 8)
extern bool fake_oled_present;      // the OLED acknowledges its address
extern int fake_i2c_fail_after;     // fail writes after this many more (-1 = never)
extern size_t fake_i2c_max_write;   // longest transfer allowed (0 = no limit)
extern uint8_t fake_oled_cmds[4096];// command bytes received, in order
extern size_t fake_oled_ncmds;
extern uint8_t fake_oled_frame[FAKE_OLED_FRAME_LEN];
extern int fake_oled_frames;        // whole frames received
extern int fake_oled_data_writes;   // transfers of display data
extern uint fake_i2c_baud;
extern uint32_t fake_watchdog_ms_at_i2c_init; // the watchdog when i2c_init() ran

// One I2C write transfer to the fake bus: what the fake i2c_write_*() calls,
// and an ssd1306_write_fn for testing the driver on its own
bool fake_oled_i2c_write(uint8_t addr, const uint8_t *src, size_t len);

// ---- watchdog ----
extern bool fake_watchdog_caused_reboot;
extern uint32_t fake_watchdog_ms;   // 0 until enabled, and once disabled
extern int fake_watchdog_updates;

// ---- leaving the firmware's endless loop ----
// When fake_exit is set: the firmware's watchdog_update() number
// fake_exit_after_updates longjmps to it with 1, and panic() with 2.
extern jmp_buf *fake_exit;
extern int fake_exit_after_updates;
extern char fake_panic_msg[256];

#endif
