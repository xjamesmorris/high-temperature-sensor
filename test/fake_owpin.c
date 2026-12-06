// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The limits checked, in microseconds, from the Maxim/ADI 1-Wire standard
// speed timing (application note 126, and the DS18B20/MAX31850 data sheets):
//   reset low 480-960; then 480 before the next slot
//   presence: devices wait 15-60 after the reset is released, then hold the
//     bus low 60-240, so it is only certain to be low from 60 to 75
//   time slot: at least 60 long, then at least 1 of recovery
//   write 0: low 60-120
//   write 1 / read: low 1-15; a device holds a 0 until at least 15 from the
//     start of the slot, so the master must sample by then
// Each slot's timed part must run with interrupts off.

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include "fake_owpin.h"
#include "fake_sdk.h"
#include "hal.h"
#include "onewire_bitbang.h"
#include "owsim.h"

int fake_owpin_resets;
int fake_owpin_slots;
uint64_t fake_owpin_max_irq_off_us;

static enum {
    IDLE,
    AFTER_RESET,    // released after a reset pulse
    AFTER_SLOT_1,   // released after a write-1 or read slot
    AFTER_SLOT_0,   // released after a write-0 slot
} phase;

static bool low;
static uint64_t t_fall;         // when the bus was last driven low
static uint64_t t_release;      // when it was last released
static bool presence;           // a device answered the last reset
static int slot_level;          // what the bus reads in this read slot

static bool irq_off;
static uint64_t t_irq_off;      // when interrupts went off

static void fail(const char *fmt, unsigned long long value) {
    fprintf(stderr, "fake 1-Wire pin: ");
    fprintf(stderr, fmt, value);
    fprintf(stderr, "\n");
    abort();
}

void fake_owpin_reset(void) {
    phase = IDLE;
    low = false;
    t_fall = t_release = 0;
    presence = false;
    slot_level = 1;
    irq_off = false;
    fake_owpin_resets = 0;
    fake_owpin_slots = 0;
    fake_owpin_max_irq_off_us = 0;
}

// Interrupts have been off since at least t
static void require_irq_off_since(uint64_t t, const char *what) {
    if (!irq_off || t_irq_off > t) {
        fprintf(stderr, "fake 1-Wire pin: %s with interrupts on (at %llu us)\n", what,
                (unsigned long long)fake_time_us);
        abort();
    }
}

void owbb_pin_low(void) {
    uint64_t now = fake_time_us;
    if (low) {
        fail("driven low twice (at %llu us)", now);
    }
    switch (phase) {
    case IDLE:
        break;
    case AFTER_RESET:
        if (now - t_release < 480) {
            fail("next slot only %llu us after a reset was released (480 minimum)", now - t_release);
        }
        break;
    case AFTER_SLOT_0:
    case AFTER_SLOT_1:
        if (now - t_fall < 61) {
            fail("time slot plus recovery only %llu us (61 minimum)", now - t_fall);
        }
        break;
    }
    low = true;
    t_fall = now;
}

void owbb_pin_release(void) {
    uint64_t now = fake_time_us;
    if (!low) {
        fail("released when not driven low (at %llu us)", now);
    }
    low = false;
    t_release = now;
    uint64_t dur = now - t_fall;
    if (dur >= 480) {
        if (dur > 960) {
            fail("reset pulse %llu us long (960 maximum)", dur);
        }
        // The presence sample follows: timed, so interrupts must be off
        require_irq_off_since(now, "reset released");
        presence = owsim_reset();
        fake_owpin_resets++;
        phase = AFTER_RESET;
    } else if (dur >= 1 && dur < 15) {
        require_irq_off_since(t_fall, "write-1/read slot");
        slot_level = owsim_slot(1);
        fake_owpin_slots++;
        phase = AFTER_SLOT_1;
    } else if (dur >= 60 && dur <= 120) {
        require_irq_off_since(t_fall, "write-0 slot");
        owsim_slot(0);
        fake_owpin_slots++;
        phase = AFTER_SLOT_0;
    } else {
        fail("bus held low for %llu us: not a reset or a time slot", dur);
    }
}

bool owbb_pin_read(void) {
    uint64_t now = fake_time_us;
    if (low) {
        fail("read while driven low (at %llu us)", now);
    }
    switch (phase) {
    case AFTER_RESET:
        if (now - t_release < 60 || now - t_release > 75) {
            fail("presence sampled %llu us after the reset (60-75 needed)", now - t_release);
        }
        require_irq_off_since(t_release, "presence sample");
        return !presence;
    case AFTER_SLOT_1:
        if (now - t_fall > 15) {
            fail("read sampled %llu us into the slot (15 maximum)", now - t_fall);
        }
        require_irq_off_since(t_fall, "read sample");
        return slot_level != 0;
    default:
        fail("bus read outside a read slot or presence window (at %llu us)", now);
    }
    return true;
}

void owbb_delay_us(uint32_t us) {
    fake_time_us += us;
}

uint32_t owbb_irq_disable(void) {
    uint32_t was_off = irq_off;
    if (!irq_off) {
        irq_off = true;
        t_irq_off = fake_time_us;
    }
    return was_off;
}

void owbb_irq_restore(uint32_t state) {
    if (!state && irq_off) {
        uint64_t off = fake_time_us - t_irq_off;
        if (off > fake_owpin_max_irq_off_us) {
            fake_owpin_max_irq_off_us = off;
        }
        irq_off = false;
    }
}

// What ct1780.c needs from the HAL, on the fake clock
void hal_sleep_ms(uint32_t ms) {
    fake_time_us += (uint64_t)ms * 1000;
}

uint64_t hal_time_us(void) {
    return fake_time_us;
}
