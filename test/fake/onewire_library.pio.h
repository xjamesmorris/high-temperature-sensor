// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Host-test stand-in for the header pioasm generates from
// lib/onewire_library/onewire_library.pio
#ifndef FAKE_ONEWIRE_LIBRARY_PIO_H
#define FAKE_ONEWIRE_LIBRARY_PIO_H

#include "hardware/pio.h"

extern const pio_program_t onewire_program;

void onewire_sm_init(PIO pio, uint sm, uint offset, uint pin_num, uint bits_per_word);
uint onewire_reset_instr(uint offset);

#endif
