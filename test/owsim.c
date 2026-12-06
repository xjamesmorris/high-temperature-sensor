// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Simulated 1-Wire bus for the host tests: see owsim.h

#include <math.h>
#include <string.h>
#include "fake_sdk.h"
#include "owsim.h"

enum {
    S_IDLE,         // not selected: waits for a reset
    S_ROM_CMD,      // receiving the ROM command
    S_SEARCH,       // Search ROM: bit, complement, master's choice; 64 times
    S_MATCH,        // Match ROM: receiving 64 address bits
    S_FUNC_CMD,     // selected: receiving the function command
    S_TX,           // sending bytes (scratchpad or ROM)
    S_CONVERTING,   // after Convert T: read slots show whether it's done
};

#define CMD_SEARCH_ROM      0xF0
#define CMD_MATCH_ROM       0x55
#define CMD_READ_ROM        0x33
#define CMD_SKIP_ROM        0xCC
#define CMD_CONVERT_T       0x44
#define CMD_READ_SCRATCHPAD 0xBE

bool owsim_stuck_low;

static owsim_dev_t devices[OWSIM_MAX_DEVICES];
static int num_devices;

void owsim_clear(void) {
    memset(devices, 0, sizeof(devices));
    num_devices = 0;
    owsim_stuck_low = false;
}

uint8_t owsim_crc8(const uint8_t *data, size_t len) {
    // Bit-serial form of x^8 + x^5 + x^4 + 1, shifting in LSB first
    uint8_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        for (int b = 0; b < 8; b++) {
            int in = (data[i] >> b) & 1;
            int fb = (crc & 1) ^ in;
            crc >>= 1;
            if (fb) {
                crc ^= 0x80 | 0x0C; // reflected 0x31
            }
        }
    }
    return crc;
}

uint64_t owsim_rom(uint8_t family, uint64_t serial) {
    uint8_t b[8];
    b[0] = family;
    for (int i = 0; i < 6; i++) {
        b[1 + i] = (uint8_t)(serial >> (8 * i));
    }
    b[7] = owsim_crc8(b, 7);
    uint64_t rom = 0;
    for (int i = 0; i < 8; i++) {
        rom |= (uint64_t)b[i] << (8 * i);
    }
    return rom;
}

void owsim_encode(uint8_t sp[OWSIM_SCRATCHPAD_LEN], double temp_c, double cold_junction_c,
                  bool fault_flag, uint8_t fault_bits, uint8_t dip_addr) {
    // 14-bit temperature in [15:2], 12-bit cold junction in [15:4]. Multiply
    // rather than shift so negative values stay well defined.
    long t = lround(temp_c / 0.25);
    long cj = lround(cold_junction_c / 0.0625);
    uint16_t tw = (uint16_t)((t * 4) | (fault_flag ? 1 : 0));
    uint16_t cw = (uint16_t)((cj * 16) | (fault_bits & 0x07));
    sp[0] = (uint8_t)tw;
    sp[1] = (uint8_t)(tw >> 8);
    sp[2] = (uint8_t)cw;
    sp[3] = (uint8_t)(cw >> 8);
    sp[4] = (uint8_t)(0xF0 | (dip_addr & 0x0F));
    sp[5] = 0xFF;
    sp[6] = 0xFF;
    sp[7] = 0xFF;
    sp[8] = owsim_crc8(sp, 8);
}

void owsim_set_reading(owsim_dev_t *dev, double temp_c, double cold_junction_c,
                       bool fault_flag, uint8_t fault_bits, uint8_t dip_addr) {
    owsim_encode(dev->next, temp_c, cold_junction_c, fault_flag, fault_bits, dip_addr);
}

owsim_dev_t *owsim_add(uint64_t rom) {
    if (num_devices >= OWSIM_MAX_DEVICES) {
        return NULL;
    }
    owsim_dev_t *dev = &devices[num_devices++];
    memset(dev, 0, sizeof(*dev));
    dev->rom = rom;
    dev->present = true;
    dev->conversion_ms = 72; // the datasheet's typical time
    owsim_set_reading(dev, 25.0, 25.0, false, 0, 0);
    memcpy(dev->scratchpad, dev->next, sizeof(dev->scratchpad));
    return dev;
}

static bool on_bus(const owsim_dev_t *dev) {
    return dev->present && !dev->mute;
}

static int rom_bit(const owsim_dev_t *dev, int i) {
    return (int)((dev->rom >> i) & 1);
}

static void start_tx(owsim_dev_t *dev, const uint8_t *bytes, int len) {
    memcpy(dev->tx, bytes, (size_t)len);
    dev->tx_bits = 8 * len;
    dev->tx_pos = 0;
    dev->state = S_TX;
}

// What the device drives in this slot: 0 pulls the bus low, 1 releases it
static int device_output(const owsim_dev_t *dev) {
    switch (dev->state) {
    case S_SEARCH:
        if (dev->phase == 0) {
            return rom_bit(dev, dev->nbits);
        }
        if (dev->phase == 1) {
            return !rom_bit(dev, dev->nbits);
        }
        return 1;
    case S_TX:
        if (dev->tx_pos < dev->tx_bits) {
            return (dev->tx[dev->tx_pos / 8] >> (dev->tx_pos % 8)) & 1;
        }
        return 1;
    case S_CONVERTING:
        if (dev->glitch_slot) {
            return 0;
        }
        return dev->signals_busy && dev->converting ? 0 : 1;
    default:
        return 1;
    }
}

static void function_command(owsim_dev_t *dev, uint8_t cmd) {
    switch (cmd) {
    case CMD_CONVERT_T:
        if (dev->ignore_converts > 0) {
            dev->ignore_converts--;
            dev->state = S_IDLE;
            return;
        }
        dev->converts++;
        dev->converting = true;
        dev->done_us = fake_time_us + (uint64_t)dev->conversion_ms * 1000;
        dev->state = S_CONVERTING;
        dev->glitch_slot = dev->glitch_converts > 0;
        if (dev->glitch_slot) {
            dev->glitch_converts--;
        }
        return;
    case CMD_READ_SCRATCHPAD:
        dev->reads++;
        start_tx(dev, dev->reads == dev->corrupt_read ? dev->corrupt : dev->scratchpad,
                 OWSIM_SCRATCHPAD_LEN);
        return;
    default:
        dev->state = S_IDLE;
        return;
    }
}

static void rom_command(owsim_dev_t *dev, uint8_t cmd) {
    dev->nbits = 0;
    dev->phase = 0;
    dev->acc = 0;
    switch (cmd) {
    case CMD_SEARCH_ROM:
        dev->state = S_SEARCH;
        return;
    case CMD_MATCH_ROM:
        dev->state = S_MATCH;
        return;
    case CMD_SKIP_ROM:
        dev->state = S_FUNC_CMD;
        return;
    case CMD_READ_ROM: {
        uint8_t bytes[8];
        for (int i = 0; i < 8; i++) {
            bytes[i] = (uint8_t)(dev->rom >> (8 * i));
        }
        start_tx(dev, bytes, 8);
        return;
    }
    default:
        dev->state = S_IDLE;
        return;
    }
}

// The device sees the slot's bus level
static void device_observe(owsim_dev_t *dev, int bus) {
    switch (dev->state) {
    case S_ROM_CMD:
    case S_FUNC_CMD:
        dev->acc |= (uint64_t)bus << dev->nbits;
        if (++dev->nbits == 8) {
            uint8_t cmd = (uint8_t)dev->acc;
            dev->nbits = 0;
            dev->acc = 0;
            if (dev->state == S_ROM_CMD) {
                rom_command(dev, cmd);
            } else {
                function_command(dev, cmd);
            }
        }
        return;
    case S_SEARCH:
        if (dev->phase < 2) {
            dev->phase++;
            return;
        }
        // The master's choice of branch: drop out unless it's our bit
        if (bus != rom_bit(dev, dev->nbits)) {
            dev->state = S_IDLE;
            return;
        }
        dev->phase = 0;
        if (++dev->nbits == 64) {
            dev->nbits = 0;
            dev->state = S_FUNC_CMD;
        }
        return;
    case S_MATCH:
        if (bus != rom_bit(dev, dev->nbits)) {
            dev->state = S_IDLE;
            return;
        }
        if (++dev->nbits == 64) {
            dev->nbits = 0;
            dev->acc = 0;
            dev->state = S_FUNC_CMD;
        }
        return;
    case S_TX:
        if (dev->tx_pos < dev->tx_bits) {
            dev->tx_pos++;
        }
        return;
    case S_CONVERTING:
        dev->glitch_slot = false;
        return;
    default:
        return;
    }
}

// A conversion finishes on the fake clock, whatever the bus is doing
static void finish_conversions(void) {
    for (int i = 0; i < num_devices; i++) {
        owsim_dev_t *dev = &devices[i];
        if (dev->converting && fake_time_us >= dev->done_us) {
            memcpy(dev->scratchpad, dev->next, sizeof(dev->scratchpad));
            dev->converting = false;
        }
    }
}

bool owsim_reset(void) {
    finish_conversions();
    bool presence = owsim_stuck_low;
    for (int i = 0; i < num_devices; i++) {
        owsim_dev_t *dev = &devices[i];
        if (!dev->present) {
            continue;
        }
        presence = true;
        dev->state = S_ROM_CMD;
        dev->nbits = 0;
        dev->acc = 0;
    }
    return presence;
}

int owsim_slot(int master_bit) {
    if (owsim_stuck_low) {
        return 0;
    }
    finish_conversions();
    int bus = master_bit & 1;
    for (int i = 0; i < num_devices; i++) {
        if (on_bus(&devices[i])) {
            bus &= device_output(&devices[i]);
        }
    }
    for (int i = 0; i < num_devices; i++) {
        if (on_bus(&devices[i])) {
            device_observe(&devices[i], bus);
        }
    }
    return bus;
}
