// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A 1-Wire bus, as the CT1780 driver uses it. Each port provides one: the
// Pico port drives the bus with PIO (ports/pico/onewire_pio.c), others bit-bang
// a GPIO (onewire_bitbang.c).

#ifndef HT_ONEWIRE_H
#define HT_ONEWIRE_H

#include <stdbool.h>
#include <stdint.h>

// ROM commands
// https://www.analog.com/en/technical-articles/guide-to-1wire-communication.html
#define ONEWIRE_READ_ROM    0x33
#define ONEWIRE_MATCH_ROM   0x55
#define ONEWIRE_SKIP_ROM    0xCC
#define ONEWIRE_SEARCH_ROM  0xF0

// Defined by each implementation
typedef struct onewire onewire_t;

// Reset the bus. Returns true if any device answered with a presence pulse.
bool onewire_reset(onewire_t *ow);

// Send a byte, LSB first
void onewire_write(onewire_t *ow, uint8_t byte);

// Read a byte, LSB first. An idle bus reads 0xFF.
uint8_t onewire_read(onewire_t *ow);

// Search the bus for devices' 64-bit ROM codes (family code in the low byte)
// and store up to max of them in roms, in search order: the 0 branch first at
// each discrepancy, from bit 0. max 0 means no limit; roms NULL just counts.
// Returns how many were found, or -1 if the search went wrong part way, e.g. a
// device was unplugged.
int onewire_search(onewire_t *ow, uint64_t *roms, int max);

#endif
