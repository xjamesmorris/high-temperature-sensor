// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Host-test stand-in for the Pico SDK's hardware/i2c.h. Writes go to a fake
// SSD1306 in test/fake_sdk.c.
#ifndef FAKE_HARDWARE_I2C_H
#define FAKE_HARDWARE_I2C_H

#include "pico/types.h"

typedef struct fake_i2c {
    int unused;
} i2c_inst_t;

extern i2c_inst_t fake_i2c0_inst;
#define i2c0 (&fake_i2c0_inst)
#define i2c_default i2c0

uint i2c_init(i2c_inst_t *i2c, uint baudrate);
int i2c_write_timeout_per_char_us(i2c_inst_t *i2c, uint8_t addr, const uint8_t *src,
                                  size_t len, bool nostop, uint timeout_per_char_us);

#endif
