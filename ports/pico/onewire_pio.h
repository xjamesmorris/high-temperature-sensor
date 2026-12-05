// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A 1-Wire bus (onewire.h) driven by PIO, using the pico-examples library in
// lib/onewire_library

#ifndef HT_ONEWIRE_PIO_H
#define HT_ONEWIRE_PIO_H

#include "hardware/pio.h"
#include "onewire.h"

// Load the 1-Wire PIO program and claim a state machine for the bus on gpio.
// Returns NULL if the PIO has no room for them.
onewire_t *onewire_pio_init(PIO pio, uint gpio);

#endif
