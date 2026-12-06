// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Driver for the CT1780 1-Wire K-type thermocouple converter, as used on the
// DFRobot Gravity SEN0656 board, on any 1-Wire bus (onewire.h).
//
// The protocol, per Sensylink's CT1780 datasheet and DFRobot's Arduino
// library (github.com/DFRobot/DFRobot_CT1780):
//   - family code 0x3B
//   - Convert T (0x44): 72 ms typical, 100 ms at most. With its own supply
//     the chip answers read slots with 0 while converting and 1 when done.
//   - Read Scratchpad (0xBE): 9 bytes, byte 8 is the Dallas CRC8 of bytes 0-7
//   - bytes 0-1: thermocouple temperature, 14 bits in [15:2], 0.25 C per
//     bit; byte 0 bit 0 is the fault flag
//   - bytes 2-3: cold-junction temperature, 12 bits in [15:4], 0.0625 C per
//     bit; byte 2 [2:0] are the fault bits
//   - byte 4 [3:0]: the address pins (the board's DIP switch, A3..A0)
// That is the MAX31850's layout. The fault flags are untested on a real
// CT1780; build with -DCT1780_CHECK_FAULT=0 to ignore the fault flag.
//
// Integrity checks beyond the vendor library's CRC and stuck-bus tests:
//   - the scratchpad is read twice, and the two copies must match, so a
//     corrupted read that happens to pass the 8-bit CRC is still rejected
//   - straight after Convert T the driver reads 8 slots to see the busy
//     signal: all 0 is busy, all 1 is not, anything else is a glitch and
//     proves nothing. Once the sensor has been seen to give it, a Convert T
//     with no busy response counts as a bus error, so a missed command can't
//     pass off the previous reading as a new one. After CT1780_MISSED_LIMIT
//     of those in a row the driver stops expecting it, so a sensor that
//     stops signalling isn't locked out.
//   - a conversion that signals busy for longer than CT1780_CONVERSION_MS
//     counts as a bus error too

#ifndef HT_CT1780_H
#define HT_CT1780_H

#include <stdbool.h>
#include <stdint.h>
#include "onewire.h"

#define CT1780_FAMILY_CODE 0x3B
#define CT1780_SCRATCHPAD_LEN 9

// Fault bits in ct1780_reading_t.fault (per the datasheet, untested)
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

// Where the conversion started by ct1780_start() is
typedef enum {
    CT1780_CONV_IDLE,       // none started
    CT1780_CONV_TIMED,      // started, no busy signal: wait CT1780_CONVERSION_MS
    CT1780_CONV_POLLING,    // started, signalling busy: ask the sensor
    CT1780_CONV_DONE,       // the sensor said it's done
} ct1780_conv_t;

typedef struct {
    onewire_t *ow;
    bool found;     // rom holds the address of a CT1780 on the bus
    uint64_t rom;   // 64-bit ROM code, family code in the low byte
    bool busy_seen; // this sensor has signalled busy during a conversion
    uint8_t missed; // Convert Ts in a row with no busy signal, once busy_seen
    ct1780_conv_t conv;
} ct1780_t;

typedef struct {
    float temp_c;           // thermocouple (hot junction) temperature
    float cold_junction_c;  // the chip's own (cold-junction) temperature
    uint8_t fault;          // CT1780_FAULT_* bits (untested on a real CT1780)
    uint8_t dip_addr;       // DIP switch address, 0-15
    uint8_t scratchpad[CT1780_SCRATCHPAD_LEN]; // raw bytes, for debugging
} ct1780_reading_t;

// Use the bus ow and look for a sensor on it. Returns dev->found.
bool ct1780_init(ct1780_t *dev, onewire_t *ow);

// Search the bus and remember the first CT1780 found. Returns dev->found.
bool ct1780_find(ct1780_t *dev);

// The longest wait for a conversion: the vendor library's fixed wait, used
// for a sensor that doesn't signal busy, and as the timeout for one that does.
// The datasheet's maximum is 100 ms.
#define CT1780_CONVERSION_MS 750

// How often to ask a sensor that signals busy whether it's done
#define CT1780_POLL_MS 5

// Convert Ts in a row without the busy signal, from a sensor that has given
// it, before the driver stops expecting it
#define CT1780_MISSED_LIMIT 3

// A reading is taken in steps so the caller can do other work while the
// sensor converts: ct1780_start(), then ct1780_busy() every CT1780_POLL_MS
// until it returns false, then ct1780_fetch(). Nothing else may use the bus
// in between. If no sensor is known, ct1780_start() searches the bus first,
// and after a bus error the next start searches again, so a sensor can be
// unplugged and swapped.

// Start a conversion. Returns CT1780_OK if one was started.
ct1780_status_t ct1780_start(ct1780_t *dev);

// Whether the conversion started by ct1780_start() is still running.
// elapsed_ms is the time since ct1780_start() returned. A sensor that
// signals busy is asked (8 read slots, under 1 ms), and is given up on if
// it's still busy at CT1780_CONVERSION_MS; one that doesn't signal is taken
// to be busy until CT1780_CONVERSION_MS.
bool ct1780_busy(ct1780_t *dev, uint32_t elapsed_ms);

// Read and decode the result of the conversion started by ct1780_start().
// out is filled in as far as the reading got.
ct1780_status_t ct1780_fetch(ct1780_t *dev, ct1780_reading_t *out);

// ct1780_start(), wait while ct1780_busy(), ct1780_fetch(): blocks for the
// conversion, about 72 ms, or CT1780_CONVERSION_MS if the sensor doesn't
// signal busy
ct1780_status_t ct1780_read(ct1780_t *dev, ct1780_reading_t *out);

// Short description of a status, e.g. "ok"
const char *ct1780_status_str(ct1780_status_t status);

// Description of a set of CT1780_FAULT_* bits, e.g. "open circuit"
const char *ct1780_fault_str(uint8_t fault);

#endif
