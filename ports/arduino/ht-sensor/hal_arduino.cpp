// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Board support (hal.h) on an Arduino core, for SAMD21 boards such as the
// Adafruit Feather M0 and Feather M0 WiFi:
//   - 1-Wire bit-banged on OW_PIN (src/onewire_bitbang.c)
//   - the OLED on the board's I2C pins (SDA and SCL, D20 and D21 on a Feather)
//   - the console on native USB and on Serial1 (TX and RX: D1 and D0 on a
//     Feather), 115200 8N1
//   - the SAMD21's watchdog
//
// On the Feather M0 WiFi the ATWINC1500 WiFi module uses D2, D4, D7, D8 and
// the SPI pins. Its enable pin, D2, has a pull-down, so the module stays off.

#include <Arduino.h>
#include <Wire.h>
#include <errno.h>
#include <stdio.h>
#include "hal.h"
#include "onewire_bitbang.h"

#if !defined(ARDUINO_ARCH_SAMD) || !defined(_SAMD21_)
#error "ht-sensor's Arduino port supports SAMD21 boards, e.g. the Adafruit Feather M0"
#endif

// Written by ports/arduino/Makefile
#if __has_include("build_info.h")
#include "build_info.h"
#else
#define HT_BUILD_COMMIT "unknown"
#endif

// The pin for the CT1780 1-Wire data line (the Gravity board's "D" pin). D5 is
// free on every Feather M0, the WiFi one included.
#ifndef OW_PIN
#define OW_PIN 5
#endif

// How long the console waits at boot for a USB terminal, so the banner isn't
// lost. Boot carries on without one, e.g. on a USB power brick.
#define USB_CONNECT_WAIT_MS 3000

#define STR_(x) #x
#define STR(x) STR_(x)

#if defined(ADAFRUIT_FEATHER_M0)
#define BOARD_NAME "feather_m0"
#else
#define BOARD_NAME "samd21 board"
#endif

// The Makefile passes the core's version
#if defined(HT_ARDUINO_CORE_VERSION) && defined(ARDUINO_SAMD_ADAFRUIT)
#define CORE_NAME "Adafruit SAMD core " STR(HT_ARDUINO_CORE_VERSION)
#elif defined(HT_ARDUINO_CORE_VERSION)
#define CORE_NAME "Arduino SAMD core " STR(HT_ARDUINO_CORE_VERSION)
#else
#define CORE_NAME "Arduino core"
#endif

const hal_info_t hal_info = {
    BOARD_NAME " samd21g18a",
    CORE_NAME,
    HT_BUILD_COMMIT,
    "D" STR(OW_PIN),
};

// The core links newlib-nano, whose printf() leaves out %f unless something
// asks for _printf_float: this does, as "-u _printf_float" would
__asm__(".global _printf_float");

// Turn on a pin's weak internal pull-up while a peripheral drives it
static void pull_up(uint32_t pin) {
    const PinDescription &p = g_APinDescription[pin];
    PORT->Group[p.ulPort].OUTSET.reg = 1ul << p.ulPin;
    PORT->Group[p.ulPort].PINCFG[p.ulPin].bit.PULLEN = 1;
}

// ---- time ----

// micros() wraps every 71 minutes: count the wraps. The main loop calls this
// many times a second, so none are missed.
uint64_t hal_time_us(void) {
    static uint32_t last;
    static uint32_t wraps;
    uint32_t now = micros();
    if (now < last) {
        wraps++;
    }
    last = now;
    return ((uint64_t)wraps << 32) | now;
}

void hal_sleep_ms(uint32_t ms) {
    delay(ms);
}

// ---- console ----

// stdout is line buffered, so each line goes out in one USB packet
static char stdout_buf[128];

void hal_console_init(void) {
    Serial1.begin(115200);
    // With nothing connected, the RX pin would float and pick up noise as
    // typed characters: hold it at the idle (high) level
    pull_up(PIN_SERIAL1_RX);
    Serial.begin(115200);
    uint32_t start = millis();
    while (!Serial.dtr() && millis() - start < USB_CONNECT_WAIT_MS) {
        delay(10);
    }
    setvbuf(stdout, stdout_buf, _IOLBF, sizeof(stdout_buf));
}

// Where printf() output ends up (newlib's system call). Like the Pico SDK,
// USB only gets it while a terminal has the port open (DTR set), so nothing
// waits on a host that isn't reading.
extern "C" int _write(int fd, const char *buf, int len) {
    if (fd != 1 && fd != 2) {
        errno = EBADF;
        return -1;
    }
    if (Serial.dtr()) {
        Serial.write((const uint8_t *)buf, (size_t)len);
    }
    Serial1.write((const uint8_t *)buf, (size_t)len);
    return len;
}

int hal_console_getchar(void) {
    if (Serial.available() > 0) {
        return Serial.read();
    }
    if (Serial1.available() > 0) {
        return Serial1.read();
    }
    return -1;
}

void hal_console_flush(void) {
    fflush(stdout);
}

// ---- watchdog ----

bool hal_watchdog_caused_reboot(void) {
    return (PM->RCAUSE.reg & PM_RCAUSE_WDT) != 0;
}

// The watchdog counts a 1.024 kHz clock (generic clock 2, from the 32.768 kHz
// ultra low power oscillator divided by 32), and times out after 2^(PER+3)
// counts: 8 ms to 16 s in powers of two. ms is rounded down to one of those.
void hal_watchdog_enable(uint32_t ms) {
    GCLK->GENDIV.reg = GCLK_GENDIV_ID(2) | GCLK_GENDIV_DIV(4); // divide by 2^(4+1)
    GCLK->GENCTRL.reg = GCLK_GENCTRL_ID(2) | GCLK_GENCTRL_GENEN |
                        GCLK_GENCTRL_SRC_OSCULP32K | GCLK_GENCTRL_DIVSEL;
    while (GCLK->STATUS.bit.SYNCBUSY) {
    }
    GCLK->CLKCTRL.reg = GCLK_CLKCTRL_ID_WDT | GCLK_CLKCTRL_CLKEN | GCLK_CLKCTRL_GEN_GCLK2;

    uint32_t counts = ms * 1024 / 1000;
    uint32_t per = 0;
    while (per < 11 && (8u << (per + 1)) <= counts) {
        per++;
    }
    WDT->CTRL.reg = 0;
    while (WDT->STATUS.bit.SYNCBUSY) {
    }
    WDT->CONFIG.reg = WDT_CONFIG_PER(per);
    WDT->CTRL.reg = WDT_CTRL_ENABLE;
    while (WDT->STATUS.bit.SYNCBUSY) {
    }
}

void hal_watchdog_feed(void) {
    // A write while the last one is still syncing (a few ms) would stall
    // the bus; skipping one feed is harmless, it's due again in a second
    if (!WDT->STATUS.bit.SYNCBUSY) {
        WDT->CLEAR.reg = WDT_CLEAR_CLEAR_KEY;
    }
}

// ---- I2C ----

// Wire sets up the SERCOM, its pins and clock, but its transfers wait on the
// bus with no time limit: SCL held low (a short, a faulty module, or one
// wired in the wrong order) would hang the firmware for good. So transfers go
// straight to Wire's SERCOM, every wait has a deadline, and a transfer that
// times out resets the SERCOM. SERCOM3 is Wire's on the Feather M0 and the
// Arduino Zero; set HT_I2C_SERCOM for a board that uses another.
#ifndef HT_I2C_SERCOM
#define HT_I2C_SERCOM SERCOM3
#endif

// The longest wait for one byte: 90 us at 100 kHz
#define I2C_BYTE_TIMEOUT_US 1000

static SercomI2cm *const i2cm = &HT_I2C_SERCOM->I2CM;
static uint32_t i2c_baud;
static bool i2c_direct; // false: HT_I2C_SERCOM isn't Wire's, so use Wire

static void i2c_setup(void) {
    Wire.begin();   // resets the SERCOM and sets the bus idle
    Wire.setClock(i2c_baud);
    pull_up(PIN_WIRE_SDA);
    pull_up(PIN_WIRE_SCL);
    i2c_direct = i2cm->CTRLA.bit.ENABLE &&
                 i2cm->CTRLA.bit.MODE == SERCOM_I2CM_CTRLA_MODE_I2C_MASTER_Val;
}

void hal_i2c_init(uint32_t baud) {
    i2c_baud = baud;
    i2c_setup();
}

// Wait until the byte just sent (address or data) is done; false on a bus
// error, lost arbitration, a NACK, or no progress for I2C_BYTE_TIMEOUT_US
static bool i2c_byte_done(void) {
    uint32_t start = micros();
    while (!i2cm->INTFLAG.bit.MB) {
        if (i2cm->INTFLAG.bit.ERROR || micros() - start > I2C_BYTE_TIMEOUT_US) {
            return false;
        }
    }
    return !(i2cm->STATUS.reg &
             (SERCOM_I2CM_STATUS_BUSERR | SERCOM_I2CM_STATUS_ARBLOST | SERCOM_I2CM_STATUS_RXNACK));
}

bool hal_i2c_write(uint8_t addr, const uint8_t *src, size_t len) {
    if (!i2c_direct) {
        Wire.beginTransmission(addr);
        size_t n = Wire.write(src, len);
        return Wire.endTransmission() == 0 && n == len;
    }
    // Writing ADDR or DATA clears the MB flag and starts the next byte
    i2cm->ADDR.reg = SERCOM_I2CM_ADDR_ADDR((uint32_t)addr << 1);
    bool ok = i2c_byte_done();
    for (size_t i = 0; ok && i < len; i++) {
        i2cm->DATA.reg = src[i];
        ok = i2c_byte_done();
    }
    if (ok) {
        i2cm->CTRLB.bit.CMD = 3; // stop
        uint32_t start = micros();
        while (i2cm->SYNCBUSY.bit.SYSOP) {
            if (micros() - start > I2C_BYTE_TIMEOUT_US) {
                ok = false;
                break;
            }
        }
    }
    if (!ok) {
        // Start again from a clean SERCOM: whatever the bus is doing, the
        // next transfer begins with the bus marked idle
        Wire.end();
        i2c_setup();
    }
    return ok;
}

// No transmit buffer in the way: a whole frame can go in one transfer
size_t hal_i2c_max_write(void) {
    return SIZE_MAX;
}

// ---- 1-Wire ----

static PortGroup *ow_port;
static uint32_t ow_mask;

onewire_t *hal_onewire_init(void) {
    const PinDescription &p = g_APinDescription[OW_PIN];
    ow_port = &PORT->Group[p.ulPort];
    ow_mask = 1ul << p.ulPin;
    // Released, with the weak pull-up. That is too weak for the bus on its
    // own; the Gravity CT1780 board has its own 1k pull-up (R2).
    pinMode(OW_PIN, INPUT_PULLUP);
    return onewire_bitbang_bus();
}

// OUT selects the pull direction while the pin is an input, and the level
// while it is an output: low for driving, high (pull-up) when released
void owbb_pin_low(void) {
    ow_port->OUTCLR.reg = ow_mask;
    ow_port->DIRSET.reg = ow_mask;
}

void owbb_pin_release(void) {
    ow_port->DIRCLR.reg = ow_mask;
    ow_port->OUTSET.reg = ow_mask;
}

bool owbb_pin_read(void) {
    return (ow_port->IN.reg & ow_mask) != 0;
}

// Timed with SysTick, which counts down at the CPU clock and reloads every
// millisecond. delayMicroseconds() is a cycle-counting loop that runs slow
// with the flash wait state, enough to miss a read slot's 15 us window.
void owbb_delay_us(uint32_t us) {
    const uint32_t reload = SysTick->LOAD + 1;
    uint32_t left = us * (F_CPU / 1000000);
    uint32_t last = SysTick->VAL;
    while (true) {
        uint32_t now = SysTick->VAL;
        uint32_t step = last >= now ? last - now : last + reload - now;
        if (step >= left) {
            break;
        }
        left -= step;
        last = now;
    }
}

uint32_t owbb_irq_disable(void) {
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    return primask;
}

void owbb_irq_restore(uint32_t state) {
    __set_PRIMASK(state);
}

// ---- errors ----

// Repeat the message, so a terminal opened later still sees it, and blink
// the LED. Stops for good: the watchdog is turned off.
void hal_panic(const char *msg) {
    WDT->CTRL.reg = 0;
    while (WDT->STATUS.bit.SYNCBUSY) {
    }
    pinMode(LED_BUILTIN, OUTPUT);
    while (true) {
        printf("*** PANIC ***\n%s\n", msg);
        fflush(stdout);
        for (int i = 0; i < 10; i++) {
            digitalWrite(LED_BUILTIN, i % 2 ? LOW : HIGH);
            delay(250);
        }
    }
}
