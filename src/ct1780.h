// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Driver for the CT1780 1-Wire K-type thermocouple converter, as used on the
// DFRobot Gravity SEN0656 board, on top of the pico-examples PIO 1-Wire
// library.
//
// The CT1780 has no public datasheet. The protocol here follows DFRobot's
// Arduino library (github.com/DFRobot/DFRobot_CT1780):
//   - family code 0x3B
//   - Convert T (0x44), then wait 750 ms
//   - Read Scratchpad (0xBE): 9 bytes, byte 8 is the Dallas CRC8 of bytes 0-7
//   - bytes 0-1: thermocouple temperature, 14 bits in [15:2], 0.25 C per bit
//   - byte 4 [3:0]: the board's DIP switch address (A3..A0)
// That layout matches the MAX31850, so the MAX31850 fault flags (byte 0
// bit 0, byte 2 [2:0]) and cold-junction temperature (bytes 2-3, 12 bits in
// [15:4], 0.0625 C per bit) are decoded too. They are UNVERIFIED on the
// CT1780; build with -DCT1780_CHECK_FAULT=0 to ignore the fault flag.
//
// Integrity checks beyond the vendor library's CRC and stuck-bus tests:
//   - the scratchpad is read twice, and the two copies must match, so a
//     corrupted read that happens to pass the 8-bit CRC is still rejected
//   - straight after Convert T the driver reads the bus: a MAX31850-style
//     device holds it low while converting. Once the sensor has been seen to
//     do that, a Convert T with no busy response counts as a bus error, so a
//     missed command can't pass off the previous reading as a new one.

#ifndef HT_CT1780_H
#define HT_CT1780_H

#include <stdbool.h>
#include <stdint.h>
#include "hardware/pio.h"
#include "onewire_library.h"

#define CT1780_FAMILY_CODE 0x3B
#define CT1780_SCRATCHPAD_LEN 9

// Fault bits in ct1780_reading_t.fault (MAX31850 layout, unverified)
#define CT1780_FAULT_OPEN          0x01 // thermocouple open circuit
#define CT1780_FAULT_SHORT_GND     0x02 // thermocouple shorted to GND
#define CT1780_FAULT_SHORT_VCC     0x04 // thermocouple shorted to VCC

typedef enum {
    CT1780_OK,
    CT1780_NO_DEVICE,       // nothing answered on the bus, or no CT1780 found
    CT1780_BUS_ERROR,       // bad CRC, stuck bus, copies differ, or no conversion
    CT1780_PROBE_FAULT,     // the converter flagged a thermocouple fault
    CT1780_OUT_OF_RANGE,    // temperature outside -270..1768 C
} ct1780_status_t;

typedef struct {
    OW ow;
    bool found;     // rom holds the address of a CT1780 on the bus
    uint64_t rom;   // 64-bit ROM code, family code in the low byte
    bool busy_seen; // this sensor has signalled busy during a conversion
} ct1780_t;

typedef struct {
    float temp_c;           // thermocouple (hot junction) temperature
    float cold_junction_c;  // board temperature (unverified on CT1780)
    uint8_t fault;          // CT1780_FAULT_* bits (unverified on CT1780)
    uint8_t dip_addr;       // DIP switch address, 0-15
    uint8_t scratchpad[CT1780_SCRATCHPAD_LEN]; // raw bytes, for debugging
} ct1780_reading_t;

// Load the 1-Wire PIO program, claim a state machine and look for a sensor.
// Returns false only if the PIO resources couldn't be claimed; whether a
// sensor was found is in dev->found.
bool ct1780_init(ct1780_t *dev, PIO pio, uint gpio);

// Search the bus and remember the first CT1780 found. Returns dev->found.
bool ct1780_find(ct1780_t *dev);

// How long a conversion takes (the vendor library's wait)
#define CT1780_CONVERSION_MS 750

// A reading is taken in two steps so the caller can do other work while the
// sensor converts: ct1780_start(), wait CT1780_CONVERSION_MS, ct1780_fetch().
// If no sensor is known, ct1780_start() searches the bus first, and after a
// bus error the next start searches again, so a sensor can be unplugged and
// swapped.

// Start a conversion. Returns CT1780_OK if one was started.
ct1780_status_t ct1780_start(ct1780_t *dev);

// Read and decode the result of the conversion started by ct1780_start().
// out is filled in as far as the reading got.
ct1780_status_t ct1780_fetch(ct1780_t *dev, ct1780_reading_t *out);

// ct1780_start(), wait, ct1780_fetch(): blocks for about 750 ms
ct1780_status_t ct1780_read(ct1780_t *dev, ct1780_reading_t *out);

// Short description of a status, e.g. "ok"
const char *ct1780_status_str(ct1780_status_t status);

// Description of a set of CT1780_FAULT_* bits, e.g. "open circuit"
const char *ct1780_fault_str(uint8_t fault);

#endif
