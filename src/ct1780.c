// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <string.h>
#include "ct1780.h"
#include "hal.h"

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

bool ct1780_init(ct1780_t *dev, onewire_t *ow) {
    memset(dev, 0, sizeof(*dev));
    dev->ow = ow;
    return ct1780_find(dev);
}

bool ct1780_find(ct1780_t *dev) {
    uint64_t roms[MAX_DEVICES];
    int n = onewire_search(dev->ow, roms, MAX_DEVICES);

    dev->found = false;
    for (int i = 0; i < n; i++) {
        uint8_t bytes[8];
        for (int b = 0; b < 8; b++) {
            bytes[b] = (uint8_t)(roms[i] >> (8 * b));
        }
        if (bytes[0] == CT1780_FAMILY_CODE && crc8(bytes, 7) == bytes[7]) {
            if (roms[i] != dev->rom) {
                // A different sensor: learn it afresh
                dev->busy_seen = false;
                dev->missed = 0;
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
    if (!onewire_reset(dev->ow)) {
        return false;
    }
    onewire_write(dev->ow, ONEWIRE_MATCH_ROM);
    for (int b = 0; b < 64; b += 8) {
        onewire_write(dev->ow, (uint8_t)(dev->rom >> b));
    }
    return true;
}

static bool read_scratchpad(ct1780_t *dev, uint8_t *sp) {
    if (!select_device(dev)) {
        return false;
    }
    onewire_write(dev->ow, CMD_READ_SCRATCHPAD);
    for (int i = 0; i < CT1780_SCRATCHPAD_LEN; i++) {
        sp[i] = onewire_read(dev->ow);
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
    dev->conv = CT1780_CONV_IDLE;
    if (!dev->found && !ct1780_find(dev)) {
        return CT1780_NO_DEVICE;
    }
    if (!select_device(dev)) {
        dev->found = false;
        return CT1780_NO_DEVICE;
    }
    onewire_write(dev->ow, CMD_CONVERT_T);

    // Read slots: a converting device answers 0 in all 8, an idle bus reads
    // 1 in all 8. A mix is a glitch and proves nothing either way.
    uint8_t answer = onewire_read(dev->ow);
    if (answer == 0x00) {
        dev->busy_seen = true;
        dev->missed = 0;
        dev->conv = CT1780_CONV_POLLING;
    } else if (answer == 0xff && dev->busy_seen) {
        // A device that has shown it signals busy, but doesn't now, has
        // missed the command. If it keeps on not signalling, stop expecting
        // it to, so it isn't locked out for good.
        if (++dev->missed >= CT1780_MISSED_LIMIT) {
            dev->busy_seen = false;
            dev->missed = 0;
        }
        dev->found = false;
        return CT1780_BUS_ERROR;
    } else {
        dev->conv = CT1780_CONV_TIMED;
    }
    return CT1780_OK;
}

bool ct1780_busy(ct1780_t *dev, uint32_t elapsed_ms) {
    switch (dev->conv) {
    case CT1780_CONV_POLLING:
        // All 1s once it's done. A byte that reads partly 0 finished part
        // way through: the next poll sees all 1s. Asked before the time
        // limit is checked, so a caller that was slow to poll isn't held
        // against a conversion that has finished.
        if (onewire_read(dev->ow) == 0xff) {
            dev->conv = CT1780_CONV_DONE;
            return false;
        }
        // Still busy: give up at the limit, and ct1780_fetch() reports it
        return elapsed_ms < CT1780_CONVERSION_MS;
    case CT1780_CONV_TIMED:
        return elapsed_ms < CT1780_CONVERSION_MS;
    default:
        return false;
    }
}

ct1780_status_t ct1780_read(ct1780_t *dev, ct1780_reading_t *out) {
    ct1780_status_t status = ct1780_start(dev);
    if (status != CT1780_OK) {
        memset(out, 0, sizeof(*out));
        return status;
    }
    uint64_t start_us = hal_time_us();
    while (ct1780_busy(dev, (uint32_t)((hal_time_us() - start_us) / 1000))) {
        hal_sleep_ms(CT1780_POLL_MS);
    }
    return ct1780_fetch(dev, out);
}

ct1780_status_t ct1780_fetch(ct1780_t *dev, ct1780_reading_t *out) {
    memset(out, 0, sizeof(*out));
    ct1780_conv_t conv = dev->conv;
    dev->conv = CT1780_CONV_IDLE;
    if (conv == CT1780_CONV_POLLING) {
        // Still signalling busy at the timeout: a stuck bus or sensor
        dev->found = false;
        return CT1780_BUS_ERROR;
    }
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
    case CT1780_BUS_ERROR:    return "1-Wire bus error (bad or inconsistent read, missed command, or conversion timeout)";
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
