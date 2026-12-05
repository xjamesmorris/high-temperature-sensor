// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A 1-Wire bus (onewire.h) bit-banged on one GPIO, at standard speed, for
// boards without the Pico's PIO. The port provides the pin and timing
// functions below.

#ifndef HT_ONEWIRE_BITBANG_H
#define HT_ONEWIRE_BITBANG_H

#include <stdbool.h>
#include <stdint.h>
#include "onewire.h"

#ifdef __cplusplus
extern "C" {
#endif

// The bus. The port sets up the pin (released, as an input) and then hands
// this out from hal_onewire_init().
onewire_t *onewire_bitbang_bus(void);

// ---- provided by the port ----

// Drive the data pin low
void owbb_pin_low(void);

// Stop driving it, so the pull-up takes the bus high
void owbb_pin_release(void);

// The bus level: true is high
bool owbb_pin_read(void);

// Busy-wait this many microseconds. This must be accurate to a microsecond
// or so: a read samples the bus 12 us into a slot, and devices only
// guarantee their answer until 15 us.
void owbb_delay_us(uint32_t us);

// Disable interrupts, returning the state for owbb_irq_restore()
uint32_t owbb_irq_disable(void);
void owbb_irq_restore(uint32_t state);

#ifdef __cplusplus
}
#endif

#endif
