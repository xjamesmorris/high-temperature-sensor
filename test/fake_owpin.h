// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A fake 1-Wire data pin for src/onewire_bitbang.c: it implements the owbb_*
// port functions on the fake clock (fake_time_us), turns the waveform the
// driver makes into resets and time slots on the simulated bus (owsim.c),
// and aborts the test on anything outside the 1-Wire standard-speed timing
// limits.

#ifndef FAKE_OWPIN_H
#define FAKE_OWPIN_H

#include <stdint.h>

// Back to idle: released, interrupts on, counters cleared
void fake_owpin_reset(void);

extern int fake_owpin_resets;           // reset pulses seen
extern int fake_owpin_slots;            // time slots seen
extern uint64_t fake_owpin_max_irq_off_us; // longest time interrupts were off

#endif
