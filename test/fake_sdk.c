// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A fake Pico SDK for the host tests: the calls ht-sensor makes, backed by a
// fake clock, a console input queue, a simulated 1-Wire bus (owsim.c) and a
// fake SSD1306.

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/i2c.h"
#include "hardware/pio.h"
#include "hardware/watchdog.h"
#include "onewire_library.pio.h"
#include "fake_sdk.h"
#include "owsim.h"

uint64_t fake_time_us;
bool fake_gpio_pulled_up[FAKE_NUM_GPIOS];
bool fake_pio_full;
bool fake_oled_present;
int fake_i2c_fail_after;
size_t fake_i2c_max_write;
uint8_t fake_oled_cmds[4096];
size_t fake_oled_ncmds;
uint8_t fake_oled_frame[FAKE_OLED_FRAME_LEN];
int fake_oled_frames;
int fake_oled_data_writes;
static size_t oled_data_pos;            // where the next display data goes
uint fake_i2c_baud;
uint32_t fake_watchdog_ms_at_i2c_init;
bool fake_watchdog_caused_reboot;
uint32_t fake_watchdog_ms;
int fake_watchdog_updates;
jmp_buf *fake_exit;
int fake_exit_after_updates;
char fake_panic_msg[256];

static char console_buf[1024];
static size_t console_head, console_tail;

#define RX_FIFO_LEN 8
static uint32_t rx_fifo[RX_FIFO_LEN];
static int rx_count;
static uint bits_per_word;
static bool sm_claimed;

#define RESET_INSTR 0xE0A5u

pio_hw_t fake_pio0_hw;
i2c_inst_t fake_i2c0_inst;
const pio_program_t onewire_program = {NULL, 0, -1};

void fake_reset(void) {
    fake_time_us = 0;
    console_head = console_tail = 0;
    memset(fake_gpio_pulled_up, 0, sizeof(fake_gpio_pulled_up));
    fake_pio_full = false;
    rx_count = 0;
    bits_per_word = 8;
    sm_claimed = false;
    fake_oled_present = true;
    fake_i2c_fail_after = -1;
    fake_i2c_max_write = 0;
    fake_oled_ncmds = 0;
    memset(fake_oled_frame, 0, sizeof(fake_oled_frame));
    fake_oled_frames = 0;
    fake_oled_data_writes = 0;
    oled_data_pos = 0;
    fake_i2c_baud = 0;
    fake_watchdog_ms_at_i2c_init = 0;
    fake_watchdog_caused_reboot = false;
    fake_watchdog_ms = 0;
    fake_watchdog_updates = 0;
    fake_exit = NULL;
    fake_exit_after_updates = 0;
    fake_panic_msg[0] = '\0';
}

static void die(const char *msg) {
    fprintf(stderr, "fake SDK: %s\n", msg);
    abort();
}

// ---- time ----

uint64_t time_us_64(void) {
    return fake_time_us;
}

void sleep_ms(uint32_t ms) {
    fake_time_us += (uint64_t)ms * 1000;
}

void sleep_until(absolute_time_t t) {
    if (t > fake_time_us) {
        fake_time_us = t;
    }
}

// ---- console ----

void fake_console_input(const char *s) {
    size_t len = strlen(s);
    if (console_tail + len > sizeof(console_buf)) {
        die("console input queue full");
    }
    memcpy(&console_buf[console_tail], s, len);
    console_tail += len;
}

size_t fake_console_pending(void) {
    return console_tail - console_head;
}

bool stdio_init_all(void) {
    return true;
}

int getchar_timeout_us(uint32_t timeout_us) {
    (void)timeout_us;
    if (console_head == console_tail) {
        return PICO_ERROR_TIMEOUT;
    }
    return (unsigned char)console_buf[console_head++];
}

void stdio_flush(void) {
    fflush(stdout);
}

void panic(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(fake_panic_msg, sizeof(fake_panic_msg), fmt, ap);
    va_end(ap);
    if (fake_exit != NULL) {
        longjmp(*fake_exit, 2);
    }
    fprintf(stderr, "panic: %s\n", fake_panic_msg);
    abort();
}

// ---- GPIO ----

void gpio_init(uint gpio) {
    if (gpio >= FAKE_NUM_GPIOS) {
        die("gpio_init: bad GPIO");
    }
    fake_gpio_pulled_up[gpio] = false;
}

void gpio_pull_up(uint gpio) {
    if (gpio >= FAKE_NUM_GPIOS) {
        die("gpio_pull_up: bad GPIO");
    }
    fake_gpio_pulled_up[gpio] = true;
}

void gpio_set_function(uint gpio, gpio_function_t fn) {
    (void)fn;
    if (gpio >= FAKE_NUM_GPIOS) {
        die("gpio_set_function: bad GPIO");
    }
}

// ---- PIO, running the 1-Wire bus simulator ----

bool pio_can_add_program(PIO pio, const pio_program_t *program) {
    (void)pio;
    (void)program;
    return !fake_pio_full;
}

int pio_add_program(PIO pio, const pio_program_t *program) {
    (void)pio;
    (void)program;
    if (fake_pio_full) {
        die("pio_add_program with no room");
    }
    return 0;
}

int pio_claim_unused_sm(PIO pio, bool required) {
    (void)pio;
    (void)required;
    sm_claimed = true;
    return 0;
}

void pio_gpio_init(PIO pio, uint pin) {
    (void)pio;
    (void)pin;
}

void onewire_sm_init(PIO pio, uint sm, uint offset, uint pin_num, uint bits) {
    (void)pio;
    (void)sm;
    (void)offset;
    (void)pin_num;
    if (bits < 1 || bits > 32) {
        die("onewire_sm_init: bad word size");
    }
    bits_per_word = bits;
    rx_count = 0;
}

uint onewire_reset_instr(uint offset) {
    return RESET_INSTR + offset;
}

static void rx_push(uint32_t word) {
    if (rx_count == RX_FIFO_LEN) {
        die("PIO RX FIFO overflow");
    }
    rx_fifo[rx_count++] = word;
}

// Each word sent is bits_per_word time slots, LSB first. The sampled bus
// levels are shifted into the ISR from the left, as the onewire program
// does (shift right, autopush), so they end up in the top bits of the word.
void pio_sm_put_blocking(PIO pio, uint sm, uint32_t data) {
    (void)pio;
    (void)sm;
    if (!sm_claimed) {
        die("PIO used before a state machine was claimed");
    }
    uint32_t isr = 0;
    for (uint i = 0; i < bits_per_word; i++) {
        int bus = owsim_slot((int)((data >> i) & 1));
        isr = (isr >> 1) | ((uint32_t)bus << 31);
    }
    rx_push(isr);
}

uint32_t pio_sm_get_blocking(PIO pio, uint sm) {
    (void)pio;
    (void)sm;
    if (rx_count == 0) {
        die("pio_sm_get_blocking with an empty RX FIFO would block forever");
    }
    uint32_t word = rx_fifo[0];
    memmove(&rx_fifo[0], &rx_fifo[1], sizeof(rx_fifo[0]) * (size_t)--rx_count);
    return word;
}

// The only instruction the library executes is the bus reset. The program
// then pushes the sampled pin: 0 if a device answered with a presence pulse.
void pio_sm_exec_wait_blocking(PIO pio, uint sm, uint instr) {
    (void)pio;
    (void)sm;
    if (instr != RESET_INSTR) {
        die("unexpected PIO instruction");
    }
    rx_push(owsim_reset() ? 0 : 1);
}

// ---- I2C, with an SSD1306 at 0x3C ----

uint i2c_init(i2c_inst_t *i2c, uint baudrate) {
    fake_watchdog_ms_at_i2c_init = fake_watchdog_ms;
    (void)i2c;
    fake_i2c_baud = baudrate;
    return baudrate;
}

// Single commands (control byte 0x80) are recorded. Display data (control
// byte 0x40) fills the frame from where the last data stopped; the column
// address command (0x21) that starts ssd1306_show() goes back to the start.
bool fake_oled_i2c_write(uint8_t addr, const uint8_t *src, size_t len) {
    if (fake_i2c_max_write != 0 && len > fake_i2c_max_write) {
        die("I2C write longer than the bus allows");
    }
    if (fake_i2c_fail_after == 0) {
        return false;
    }
    if (fake_i2c_fail_after > 0) {
        fake_i2c_fail_after--;
    }
    if (!fake_oled_present || addr != 0x3C) {
        return false;
    }
    if (len == 2 && src[0] == 0x80) {
        if (fake_oled_ncmds < sizeof(fake_oled_cmds)) {
            fake_oled_cmds[fake_oled_ncmds++] = src[1];
        }
        if (src[1] == 0x21) {
            oled_data_pos = 0;
        }
    } else if (len >= 2 && src[0] == 0x40) {
        size_t n = len - 1;
        if (oled_data_pos + n > FAKE_OLED_FRAME_LEN) {
            die("more display data than a frame");
        }
        memcpy(&fake_oled_frame[oled_data_pos], &src[1], n);
        oled_data_pos += n;
        fake_oled_data_writes++;
        if (oled_data_pos == FAKE_OLED_FRAME_LEN) {
            fake_oled_frames++;
            oled_data_pos = 0;
        }
    } else {
        die("unexpected I2C write to the SSD1306");
    }
    return true;
}

int i2c_write_timeout_per_char_us(i2c_inst_t *i2c, uint8_t addr, const uint8_t *src,
                                  size_t len, bool nostop, uint timeout_per_char_us) {
    (void)i2c;
    (void)nostop;
    (void)timeout_per_char_us;
    return fake_oled_i2c_write(addr, src, len) ? (int)len : PICO_ERROR_GENERIC;
}

// ---- watchdog ----

bool watchdog_enable_caused_reboot(void) {
    return fake_watchdog_caused_reboot;
}

void watchdog_disable(void) {
    fake_watchdog_ms = 0;
}

void watchdog_enable(uint32_t delay_ms, bool pause_on_debug) {
    (void)pause_on_debug;
    fake_watchdog_ms = delay_ms;
}

void watchdog_update(void) {
    fake_watchdog_updates++;
    if (fake_exit != NULL && fake_watchdog_updates == fake_exit_after_updates) {
        longjmp(*fake_exit, 1);
    }
}
