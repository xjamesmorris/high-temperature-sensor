// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Bit-banged 1-Wire master, standard speed. Timings follow Maxim/ADI
// application note 126 ("1-Wire Communication Through Software"), with the
// read sample taken a little early to leave room for the port's overhead.
// Interrupts are off for the timed part of each slot, at most ~70 us.

#include <stddef.h>
#include "onewire_bitbang.h"

// All in microseconds
#define T_RESET_LOW     480 // reset pulse (H)
#define T_PRESENCE      70  // release to presence sample (I)
#define T_RESET_REST    410 // rest of the reset time slot (J)
#define T_LOW_1         3   // write-1 or read slot: low time (1-15)
#define T_SAMPLE        9   // then until the read sample: 12 us into the slot
#define T_REST_1        53  // rest of the slot, plus recovery
#define T_LOW_0         60  // write-0 slot: low time (60-120) (C)
#define T_REST_0        10  // recovery (D)

struct onewire {
    int unused;
};

static struct onewire bus;

onewire_t *onewire_bitbang_bus(void) {
    return &bus;
}

bool onewire_reset(onewire_t *ow) {
    (void)ow;
    owbb_pin_low();
    owbb_delay_us(T_RESET_LOW);
    uint32_t irq = owbb_irq_disable();
    owbb_pin_release();
    owbb_delay_us(T_PRESENCE);
    bool presence = !owbb_pin_read();
    owbb_irq_restore(irq);
    owbb_delay_us(T_RESET_REST);
    return presence;
}

// One time slot. Writes bit; for a 1, this is also a read slot, and the
// return value is the bus level the device left at the sample point.
static bool slot(bool bit) {
    bool level = false;
    uint32_t irq = owbb_irq_disable();
    owbb_pin_low();
    if (bit) {
        owbb_delay_us(T_LOW_1);
        owbb_pin_release();
        owbb_delay_us(T_SAMPLE);
        level = owbb_pin_read();
        owbb_irq_restore(irq);
        owbb_delay_us(T_REST_1);
    } else {
        owbb_delay_us(T_LOW_0);
        owbb_pin_release();
        owbb_irq_restore(irq);
        owbb_delay_us(T_REST_0);
    }
    return level;
}

void onewire_write(onewire_t *ow, uint8_t byte) {
    (void)ow;
    for (int i = 0; i < 8; i++) {
        slot((byte >> i) & 1);
    }
}

uint8_t onewire_read(onewire_t *ow) {
    (void)ow;
    uint8_t byte = 0;
    for (int i = 0; i < 8; i++) {
        if (slot(true)) {
            byte |= (uint8_t)(1u << i);
        }
    }
    return byte;
}

// The search from Maxim/ADI application note 187. Each pass reads every ROM
// bit and its complement from all devices at once, and picks a branch where
// they differ; the next pass takes the other branch at the last place this
// one took 0.
int onewire_search(onewire_t *ow, uint64_t *roms, int max) {
    uint64_t rom = 0;
    int last_zero = -1; // where the previous pass last took the 0 branch
    int found = 0;
    do {
        if (!onewire_reset(ow)) {
            return 0;
        }
        onewire_write(ow, ONEWIRE_SEARCH_ROM);
        int branch = last_zero;
        last_zero = -1;
        for (int i = 0; i < 64; i++) {
            bool bit = slot(true);
            bool complement = slot(true);
            bool dir;
            if (bit && complement) {
                return -1; // nobody answered: a device left mid-search
            } else if (bit != complement) {
                dir = bit; // every remaining device has this bit
            } else if (i == branch) {
                dir = true; // the 0 branch was done last pass
            } else if (i > branch) {
                dir = false;
            } else {
                dir = (rom >> i) & 1; // same way as last pass
            }
            if (!bit && !complement && !dir) {
                last_zero = i;
            }
            slot(dir);
            if (dir) {
                rom |= 1ull << i;
            } else {
                rom &= ~(1ull << i);
            }
        }
        if (roms != NULL) {
            roms[found] = rom;
        }
        found++;
    } while (last_zero >= 0 && (max == 0 || found < max));
    return found;
}
