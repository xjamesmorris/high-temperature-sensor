// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <stddef.h>
#include "hardware/gpio.h"
#include "onewire_library.h"
#include "onewire_pio.h"

struct onewire {
    OW ow;
};

static struct onewire bus;

onewire_t *onewire_pio_init(PIO pio, uint gpio) {
    if (!pio_can_add_program(pio, &onewire_program)) {
        return NULL;
    }
    uint offset = pio_add_program(pio, &onewire_program);
    if (!ow_init(&bus.ow, pio, offset, gpio)) {
        return NULL;
    }
    // Replace the pad's default pull-down with the weak pull-up. That is too
    // weak for the bus on its own; the Gravity CT1780 board has its own 1k
    // pull-up (R2).
    gpio_pull_up(gpio);
    return &bus;
}

bool onewire_reset(onewire_t *ow) {
    return ow_reset(&ow->ow);
}

void onewire_write(onewire_t *ow, uint8_t byte) {
    ow_send(&ow->ow, byte);
}

uint8_t onewire_read(onewire_t *ow) {
    return ow_read(&ow->ow);
}

int onewire_search(onewire_t *ow, uint64_t *roms, int max) {
    return ow_romsearch(&ow->ow, roms, max, ONEWIRE_SEARCH_ROM);
}
