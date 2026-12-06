// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Simulated 1-Wire bus for the host tests.
//
// The fake PIO (fake_sdk.c) turns each bit the onewire library sends into a
// time slot on this bus. Devices answer slot by slot, as real ones do: a
// reset gives a presence pulse, then ROM commands (Search, Match, Read, Skip)
// and the CT1780 function commands (Convert T, Read Scratchpad) are decoded
// bit by bit. A slot's bus level is the AND of the master's bit and every
// device's output, as on the open-drain bus.

#ifndef OWSIM_H
#define OWSIM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OWSIM_MAX_DEVICES 24
#define OWSIM_SCRATCHPAD_LEN 9

typedef struct {
    uint64_t rom;           // family code in the low byte, CRC in the high byte
    bool present;           // connected to the bus
    bool mute;              // answers reset but nothing after (contact lost)
    bool signals_busy;      // answers read slots with 0 while converting
    uint32_t conversion_ms; // how long Convert T takes (72 ms by default)
    int ignore_converts;    // how many Convert T commands to miss
    int glitch_converts;    // how many Convert Ts to follow with a read slot
                            // that reads 0, as a noise spike would
    bool glitch_slot;       // the next read slot reads 0

    uint8_t next[OWSIM_SCRATCHPAD_LEN];       // what the next conversion produces
    uint8_t scratchpad[OWSIM_SCRATCHPAD_LEN]; // what Read Scratchpad returns:
                                              // next, once a conversion is done

    // Read Scratchpad number corrupt_read (1 = the next one) sends corrupt[]
    // instead. 0 = never.
    int corrupt_read;
    uint8_t corrupt[OWSIM_SCRATCHPAD_LEN];

    int converts;           // Convert T commands acted on
    int reads;              // Read Scratchpad commands

    // protocol state
    bool converting;        // until done_us on the fake clock
    uint64_t done_us;
    int state;
    int nbits;
    int phase;
    uint64_t acc;
    uint8_t tx[OWSIM_SCRATCHPAD_LEN];
    int tx_bits;
    int tx_pos;
} owsim_dev_t;

// The bus is held low, e.g. a short or a stuck device
extern bool owsim_stuck_low;

// Remove all devices and clear owsim_stuck_low
void owsim_clear(void);

// Connect a device. Its scratchpad starts as a valid 25.00 C reading.
owsim_dev_t *owsim_add(uint64_t rom);

// Dallas/Maxim CRC8, written independently of the one in ct1780.c
uint8_t owsim_crc8(const uint8_t *data, size_t len);

// A ROM code with a valid CRC byte: family, 48-bit serial, CRC
uint64_t owsim_rom(uint8_t family, uint64_t serial);

// Encode a MAX31850-layout scratchpad with a valid CRC.
// fault_flag sets byte 0 bit 0; fault_bits (CT1780_FAULT_*) go in byte 2.
void owsim_encode(uint8_t sp[OWSIM_SCRATCHPAD_LEN], double temp_c, double cold_junction_c,
                  bool fault_flag, uint8_t fault_bits, uint8_t dip_addr);

// Set the reading the device's next conversion produces
void owsim_set_reading(owsim_dev_t *dev, double temp_c, double cold_junction_c,
                       bool fault_flag, uint8_t fault_bits, uint8_t dip_addr);

// Called by the fake PIO
bool owsim_reset(void);             // true if any device gave a presence pulse
int owsim_slot(int master_bit);     // one time slot: returns the bus level

#endif
