// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <string.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "ct1780.h"
#include "ow_rom.h"

#ifndef CT1780_CHECK_FAULT
#define CT1780_CHECK_FAULT 1
#endif

#define CMD_CONVERT_T       0x44
#define CMD_READ_SCRATCHPAD 0xBE

// Valid range used by the vendor library
#define TEMP_MIN_C (-270.0f)
#define TEMP_MAX_C 1768.0f

// Most 1-Wire devices (of any kind) looked at in a bus search. A search finds
// devices in ROM-code order, so this needs room for other sensors that sort
// before a CT1780. 16 also matches the CT1780's 16 DIP switch addresses.
#define MAX_DEVICES 16

// Dallas/Maxim 1-Wire CRC8 (polynomial x^8 + x^5 + x^4 + 1, LSB first)
static uint8_t crc8(const uint8_t *data, size_t len) {
    uint8_t crc = 0;
    while (len--) {
        uint8_t in = *data++;
        for (int i = 0; i < 8; i++) {
            uint8_t mix = (crc ^ in) & 0x01;
            crc >>= 1;
            if (mix) {
                crc ^= 0x8C;
            }
            in >>= 1;
        }
    }
    return crc;
}

bool ct1780_init(ct1780_t *dev, PIO pio, uint gpio) {
    memset(dev, 0, sizeof(*dev));
    if (!pio_can_add_program(pio, &onewire_program)) {
        return false;
    }
    uint offset = pio_add_program(pio, &onewire_program);
    if (!ow_init(&dev->ow, pio, offset, gpio)) {
        return false;
    }
    // Replace the pad's default pull-down with the weak pull-up. That is too
    // weak for the bus on its own; the Gravity CT1780 board has its own 1k
    // pull-up (R2).
    gpio_pull_up(gpio);
    ct1780_find(dev);
    return true;
}

bool ct1780_find(ct1780_t *dev) {
    uint64_t roms[MAX_DEVICES];
    int n = ow_romsearch(&dev->ow, roms, MAX_DEVICES, OW_SEARCH_ROM);

    dev->found = false;
    for (int i = 0; i < n; i++) {
        uint8_t bytes[8];
        for (int b = 0; b < 8; b++) {
            bytes[b] = (uint8_t)(roms[i] >> (8 * b));
        }
        if (bytes[0] == CT1780_FAMILY_CODE && crc8(bytes, 7) == bytes[7]) {
            if (roms[i] != dev->rom) {
                dev->busy_seen = false; // a different sensor: learn it afresh
            }
            dev->rom = roms[i];
            dev->found = true;
            break;
        }
    }
    return dev->found;
}

// Reset the bus and address our sensor. Returns false if nothing answered.
static bool select_device(ct1780_t *dev) {
    if (!ow_reset(&dev->ow)) {
        return false;
    }
    ow_send(&dev->ow, OW_MATCH_ROM);
    for (int b = 0; b < 64; b += 8) {
        ow_send(&dev->ow, (uint)(dev->rom >> b) & 0xff);
    }
    return true;
}

static bool read_scratchpad(ct1780_t *dev, uint8_t *sp) {
    if (!select_device(dev)) {
        return false;
    }
    ow_send(&dev->ow, CMD_READ_SCRATCHPAD);
    for (int i = 0; i < CT1780_SCRATCHPAD_LEN; i++) {
        sp[i] = ow_read(&dev->ow);
    }
    return true;
}

static bool all_equal(const uint8_t *data, size_t len) {
    for (size_t i = 1; i < len; i++) {
        if (data[i] != data[0]) {
            return false;
        }
    }
    return true;
}

ct1780_status_t ct1780_start(ct1780_t *dev) {
    if (!dev->found && !ct1780_find(dev)) {
        return CT1780_NO_DEVICE;
    }
    if (!select_device(dev)) {
        dev->found = false;
        return CT1780_NO_DEVICE;
    }
    ow_send(&dev->ow, CMD_CONVERT_T);

    // Read slots: a converting MAX31850-style device answers 0, an idle bus
    // reads 1. A device that has shown it signals busy but doesn't now has
    // missed the command.
    bool busy = ow_read(&dev->ow) != 0xff;
    if (busy) {
        dev->busy_seen = true;
    } else if (dev->busy_seen) {
        dev->found = false;
        return CT1780_BUS_ERROR;
    }
    return CT1780_OK;
}

ct1780_status_t ct1780_read(ct1780_t *dev, ct1780_reading_t *out) {
    ct1780_status_t status = ct1780_start(dev);
    if (status != CT1780_OK) {
        memset(out, 0, sizeof(*out));
        return status;
    }
    sleep_ms(CT1780_CONVERSION_MS);
    return ct1780_fetch(dev, out);
}

ct1780_status_t ct1780_fetch(ct1780_t *dev, ct1780_reading_t *out) {
    memset(out, 0, sizeof(*out));
    uint8_t *sp = out->scratchpad;
    if (!dev->found || !read_scratchpad(dev, sp)) {
        dev->found = false;
        return CT1780_NO_DEVICE;
    }

    // Read it a second time: noise that slips past the 8-bit CRC won't
    // corrupt both copies the same way
    uint8_t again[CT1780_SCRATCHPAD_LEN];
    if (all_equal(sp, CT1780_SCRATCHPAD_LEN) || crc8(sp, 8) != sp[8] ||
            !read_scratchpad(dev, again) || memcmp(sp, again, sizeof(again)) != 0) {
        // Possibly a different sensor now, which won't answer our ROM code:
        // search again next time
        dev->found = false;
        return CT1780_BUS_ERROR;
    }

    // Arithmetic right shifts keep the sign of the 14-bit and 12-bit values
    out->temp_c = (float)((int16_t)((sp[1] << 8) | sp[0]) >> 2) * 0.25f;
    out->cold_junction_c = (float)((int16_t)((sp[3] << 8) | sp[2]) >> 4) * 0.0625f;
    out->fault = sp[2] & 0x07;
    out->dip_addr = sp[4] & 0x0F;

#if CT1780_CHECK_FAULT
    if (sp[0] & 0x01) {
        return CT1780_PROBE_FAULT;
    }
#endif
    if (out->temp_c < TEMP_MIN_C || out->temp_c > TEMP_MAX_C) {
        return CT1780_OUT_OF_RANGE;
    }
    return CT1780_OK;
}

const char *ct1780_status_str(ct1780_status_t status) {
    switch (status) {
    case CT1780_OK:           return "ok";
    case CT1780_NO_DEVICE:    return "no CT1780 found on the 1-Wire bus";
    case CT1780_BUS_ERROR:    return "1-Wire bus error (bad or inconsistent read, or missed command)";
    case CT1780_PROBE_FAULT:  return "thermocouple fault";
    case CT1780_OUT_OF_RANGE: return "reading out of range";
    }
    return "unknown";
}

const char *ct1780_fault_str(uint8_t fault) {
    if (fault & CT1780_FAULT_OPEN) {
        return "open circuit";
    }
    if (fault & CT1780_FAULT_SHORT_GND) {
        return "short to GND";
    }
    if (fault & CT1780_FAULT_SHORT_VCC) {
        return "short to VCC";
    }
    return "no fault bits set";
}
