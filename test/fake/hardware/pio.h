// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Host-test stand-in for the Pico SDK's hardware/pio.h. The state machine
// calls are backed by a simulated 1-Wire bus (test/owsim.c) instead of the
// onewire PIO program.
#ifndef FAKE_HARDWARE_PIO_H
#define FAKE_HARDWARE_PIO_H

#include "pico/types.h"

typedef struct fake_pio {
    int unused;
} pio_hw_t;
typedef pio_hw_t *PIO;

extern pio_hw_t fake_pio0_hw;
#define pio0 (&fake_pio0_hw)

typedef struct pio_program {
    const uint16_t *instructions;
    uint8_t length;
    int8_t origin;
} pio_program_t;

bool pio_can_add_program(PIO pio, const pio_program_t *program);
int pio_add_program(PIO pio, const pio_program_t *program);
int pio_claim_unused_sm(PIO pio, bool required);
void pio_gpio_init(PIO pio, uint pin);
void pio_sm_put_blocking(PIO pio, uint sm, uint32_t data);
uint32_t pio_sm_get_blocking(PIO pio, uint sm);
void pio_sm_exec_wait_blocking(PIO pio, uint sm, uint instr);

#endif
