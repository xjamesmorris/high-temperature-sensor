// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Tests for src/ct1780.c on the simulated bus. Built three times: on the
// Pico's PIO bus, the same with -DCT1780_CHECK_FAULT=0, and on the bit-banged
// bus (-DTEST_BITBANG), its waveform checked by the fake pin (fake_owpin.c).

#include "ct1780.h"
#include "fake_sdk.h"
#include "owsim.h"
#include "test.h"
#ifdef TEST_BITBANG
#include "fake_owpin.h"
#include "onewire_bitbang.h"
#else
#include "onewire_pio.h"
#endif

#ifndef CT1780_CHECK_FAULT
#define CT1780_CHECK_FAULT 1
#endif

#define GPIO 19

static ct1780_t dev;

static void test_setup(void) {
    fake_reset();
    owsim_clear();
#ifdef TEST_BITBANG
    fake_owpin_reset();
#endif
    memset(&dev, 0xA5, sizeof(dev)); // init must not rely on a zeroed struct
}

// Set up the bus and the driver, as the firmware does at boot. Returns
// whether a sensor was found.
static bool init(void) {
#ifdef TEST_BITBANG
    onewire_t *ow = onewire_bitbang_bus();
#else
    onewire_t *ow = onewire_pio_init(pio0, GPIO);
#endif
    CHECK(ow != NULL);
    bool found = ct1780_init(&dev, ow);
    CHECK(found == dev.found);
    return found;
}

static owsim_dev_t *add_ct1780(uint64_t serial) {
    owsim_dev_t *sim = owsim_add(owsim_rom(CT1780_FAMILY_CODE, serial));
    sim->signals_busy = true;
    return sim;
}

static ct1780_status_t read_with(owsim_dev_t *sim, double temp_c, ct1780_reading_t *r) {
    owsim_set_reading(sim, temp_c, 24.0, false, 0, 3);
    return ct1780_read(&dev, r);
}

static void test_reads_a_temperature(void) {
    owsim_dev_t *sim = add_ct1780(0x0102030405ull);
    owsim_set_reading(sim, 23.25, 21.5, false, 0, 5);

    CHECK(init());
    CHECK(dev.rom == sim->rom);
    CHECK(!dev.busy_seen);
#ifndef TEST_BITBANG
    CHECK(fake_gpio_pulled_up[GPIO]);
#endif

    uint64_t before = fake_time_us;
    ct1780_reading_t r;
    CHECK_INT(ct1780_read(&dev, &r), CT1780_OK);
    // Polled until done: the 72 ms conversion, plus at most one poll interval
    // and the bus traffic. On the bit-banged bus the fake clock counts every
    // slot, about 30 ms for the start, the polls and both scratchpad reads.
    uint64_t took_us = fake_time_us - before;
    CHECK(took_us >= sim->conversion_ms * 1000ull);
    CHECK(took_us < (sim->conversion_ms + CT1780_POLL_MS + 35) * 1000ull);
    CHECK_DOUBLE(r.temp_c, 23.25);
    CHECK_DOUBLE(r.cold_junction_c, 21.5);
    CHECK_INT(r.fault, 0);
    CHECK_INT(r.dip_addr, 5);
    CHECK(memcmp(r.scratchpad, sim->next, CT1780_SCRATCHPAD_LEN) == 0);
    CHECK(dev.busy_seen);
    CHECK_INT(sim->converts, 1);
    CHECK_INT(sim->reads, 2); // the scratchpad is read twice and compared
}

static void test_temperature_decoding(void) {
    owsim_dev_t *sim = add_ct1780(1);
    init();
    // Every quarter degree from -270 to 1768 C, the driver's valid range
    for (int q = -270 * 4; q <= 1768 * 4; q++) {
        ct1780_reading_t r;
        double t = q / 4.0;
        ct1780_status_t status = read_with(sim, t, &r);
        if (status != CT1780_OK || r.temp_c != (float)t) {
            CHECK_INT(status, CT1780_OK);
            CHECK_DOUBLE(r.temp_c, t);
            break;
        }
    }
}

static void test_cold_junction_and_dip_decoding(void) {
    owsim_dev_t *sim = add_ct1780(2);
    init();
    const double cjs[] = {-55.0, -5.0625, -0.0625, 0.0, 0.0625, 25.5, 127.9375};
    for (size_t i = 0; i < sizeof(cjs) / sizeof(cjs[0]); i++) {
        uint8_t dip = (uint8_t)(i * 2 + 1);
        owsim_set_reading(sim, 100.0, cjs[i], false, 0, dip);
        ct1780_reading_t r;
        CHECK_INT(ct1780_read(&dev, &r), CT1780_OK);
        CHECK_DOUBLE(r.cold_junction_c, cjs[i]);
        CHECK_INT(r.dip_addr, dip);
    }
    for (uint8_t dip = 0; dip < 16; dip++) {
        owsim_set_reading(sim, 100.0, 20.0, false, 0, dip);
        ct1780_reading_t r;
        CHECK_INT(ct1780_read(&dev, &r), CT1780_OK);
        CHECK_INT(r.dip_addr, dip);
    }
}

static void test_out_of_range(void) {
    owsim_dev_t *sim = add_ct1780(3);
    init();
    const double temps[] = {-270.25, -2048.0, 1768.25, 2047.75};
    for (size_t i = 0; i < sizeof(temps) / sizeof(temps[0]); i++) {
        ct1780_reading_t r;
        CHECK_INT(read_with(sim, temps[i], &r), CT1780_OUT_OF_RANGE);
        CHECK_DOUBLE(r.temp_c, temps[i]); // still decoded, for the "?" report
    }
}

static void test_probe_fault(void) {
    owsim_dev_t *sim = add_ct1780(4);
    init();
    const uint8_t faults[] = {CT1780_FAULT_OPEN, CT1780_FAULT_SHORT_GND, CT1780_FAULT_SHORT_VCC};
    for (size_t i = 0; i < sizeof(faults) / sizeof(faults[0]); i++) {
        owsim_set_reading(sim, 2047.75, 22.0, true, faults[i], 0);
        ct1780_reading_t r;
        ct1780_status_t status = ct1780_read(&dev, &r);
#if CT1780_CHECK_FAULT
        CHECK_INT(status, CT1780_PROBE_FAULT);
#else
        // The fault flag is ignored; the open-circuit reading is out of range
        CHECK_INT(status, CT1780_OUT_OF_RANGE);
#endif
        CHECK_INT(r.fault, faults[i]);
        CHECK_DOUBLE(r.cold_junction_c, 22.0);
    }

    // The fault flag with an in-range temperature
    owsim_set_reading(sim, 300.0, 22.0, true, CT1780_FAULT_OPEN, 0);
    ct1780_reading_t r;
    CHECK_INT(ct1780_read(&dev, &r), CT1780_CHECK_FAULT ? CT1780_PROBE_FAULT : CT1780_OK);
    CHECK_DOUBLE(r.temp_c, 300.0);
}

static void test_no_device(void) {
    init();
    CHECK(!dev.found);
    ct1780_reading_t r;
    memset(&r, 0x5A, sizeof(r));
    CHECK_INT(ct1780_read(&dev, &r), CT1780_NO_DEVICE);
    CHECK_DOUBLE(r.temp_c, 0.0); // cleared, not left as garbage
    CHECK_INT(r.scratchpad[0], 0);
    CHECK_INT(ct1780_fetch(&dev, &r), CT1780_NO_DEVICE);
}

#ifndef TEST_BITBANG
static void test_no_pio_room(void) {
    fake_pio_full = true;
    CHECK(onewire_pio_init(pio0, GPIO) == NULL);
}
#endif

static void test_found_among_other_devices(void) {
    // DS18B20s (0x28) and a DS2401 (0x01) sort before a CT1780 (0x3B) in a
    // search, so they come back first
    for (int i = 0; i < 4; i++) {
        owsim_add(owsim_rom(0x28, 100 + (uint64_t)i));
    }
    owsim_add(owsim_rom(0x01, 9));
    owsim_dev_t *sim = add_ct1780(5);
    owsim_set_reading(sim, 55.5, 20.0, false, 0, 0);
    init();
    CHECK(dev.found);
    CHECK(dev.rom == sim->rom);
    ct1780_reading_t r;
    CHECK_INT(ct1780_read(&dev, &r), CT1780_OK);
    CHECK_DOUBLE(r.temp_c, 55.5);
}

static void test_search_limit(void) {
    // Up to 16 devices are looked at: the CT1780 can be the 16th
    for (int i = 0; i < 15; i++) {
        owsim_add(owsim_rom(0x28, 200 + (uint64_t)i));
    }
    owsim_dev_t *sim = add_ct1780(6);
    init();
    CHECK(dev.found);
    CHECK(dev.rom == sim->rom);

    // ...but not the 17th
    owsim_add(owsim_rom(0x28, 999));
    CHECK(!ct1780_find(&dev));
}

static void test_rom_with_bad_crc_ignored(void) {
    owsim_add(owsim_rom(CT1780_FAMILY_CODE, 7) ^ (1ull << 60));
    init();
    CHECK(!dev.found);

    owsim_dev_t *good = add_ct1780(8);
    CHECK(ct1780_find(&dev));
    CHECK(dev.rom == good->rom);
}

static void test_scratchpad_crc_error(void) {
    owsim_dev_t *sim = add_ct1780(9);
    init();
    owsim_set_reading(sim, 42.0, 20.0, false, 0, 0);
    sim->next[8] ^= 0x01;
    ct1780_reading_t r;
    CHECK_INT(ct1780_read(&dev, &r), CT1780_BUS_ERROR);
    CHECK(!dev.found); // the next start searches again

    owsim_set_reading(sim, 42.0, 20.0, false, 0, 0);
    CHECK_INT(ct1780_read(&dev, &r), CT1780_OK);
    CHECK(dev.found);
    CHECK_DOUBLE(r.temp_c, 42.0);
}

static void test_copies_must_match(void) {
    owsim_dev_t *sim = add_ct1780(10);
    init();
    owsim_set_reading(sim, 42.0, 20.0, false, 0, 0);

    // A corrupted copy that still has a valid CRC: either read
    for (int which = 1; which <= 2; which++) {
        sim->reads = 0;
        sim->corrupt_read = which;
        owsim_encode(sim->corrupt, 642.0, 20.0, false, 0, 0);
        ct1780_reading_t r;
        CHECK_INT(ct1780_read(&dev, &r), CT1780_BUS_ERROR);
        CHECK(!dev.found);
    }
    sim->corrupt_read = 0;
    ct1780_reading_t r;
    CHECK_INT(ct1780_read(&dev, &r), CT1780_OK);
    CHECK_DOUBLE(r.temp_c, 42.0);
}

static void test_stuck_low_bus(void) {
    add_ct1780(11);
    init();
    CHECK_INT(ct1780_start(&dev), CT1780_OK);

    // A bus held low reads as all zeros, which passes the CRC check
    owsim_stuck_low = true;
    ct1780_reading_t r;
    CHECK_INT(ct1780_fetch(&dev, &r), CT1780_BUS_ERROR);
    CHECK(!dev.found);
    // A search on it finds no CT1780
    CHECK_INT(ct1780_start(&dev), CT1780_NO_DEVICE);

    owsim_stuck_low = false;
    CHECK_INT(ct1780_read(&dev, &r), CT1780_OK);
}

static void test_unplugged(void) {
    owsim_dev_t *sim = add_ct1780(12);
    init();

    // Unplugged between start and fetch: the released bus reads as done,
    // then nothing answers the scratchpad read
    CHECK_INT(ct1780_start(&dev), CT1780_OK);
    sim->present = false;
    CHECK(!ct1780_busy(&dev, CT1780_POLL_MS));
    ct1780_reading_t r;
    CHECK_INT(ct1780_fetch(&dev, &r), CT1780_NO_DEVICE);
    CHECK(!dev.found);

    // While unplugged
    CHECK_INT(ct1780_start(&dev), CT1780_NO_DEVICE);

    // Plugged back in
    sim->present = true;
    CHECK_INT(ct1780_read(&dev, &r), CT1780_OK);
}

static void test_missed_convert_detected(void) {
    owsim_dev_t *sim = add_ct1780(13);
    init();
    ct1780_reading_t r;
    CHECK_INT(read_with(sim, 30.0, &r), CT1780_OK);
    CHECK(dev.busy_seen);

    // The sensor misses Convert T: its old reading must not come back as new
    sim->ignore_converts = 1;
    CHECK_INT(read_with(sim, 31.0, &r), CT1780_BUS_ERROR);
    CHECK(!dev.found);

    // Same sensor found again: it keeps busy_seen
    CHECK_INT(read_with(sim, 32.0, &r), CT1780_OK);
    CHECK_DOUBLE(r.temp_c, 32.0);
    CHECK(dev.busy_seen);
}

static void test_sensor_without_busy_signal(void) {
    owsim_dev_t *sim = add_ct1780(14);
    sim->signals_busy = false;
    init();
    ct1780_reading_t r;
    CHECK_INT(read_with(sim, 30.0, &r), CT1780_OK);
    CHECK(!dev.busy_seen);
    // The check stays off, so a missed Convert T can't be told apart
    sim->ignore_converts = 1;
    CHECK_INT(read_with(sim, 31.0, &r), CT1780_OK);
    CHECK_DOUBLE(r.temp_c, 30.0);
}

static void test_without_busy_signal_waits_the_full_time(void) {
    owsim_dev_t *sim = add_ct1780(17);
    sim->signals_busy = false;
    init();
    uint64_t before = fake_time_us;
    ct1780_reading_t r;
    CHECK_INT(read_with(sim, 33.5, &r), CT1780_OK);
    CHECK(fake_time_us - before >= CT1780_CONVERSION_MS * 1000ull);
    CHECK_DOUBLE(r.temp_c, 33.5);
}

static void test_slow_conversion_waited_for(void) {
    owsim_dev_t *sim = add_ct1780(18);
    sim->conversion_ms = 400; // slower than the datasheet's 100 ms
    init();
    ct1780_reading_t r;
    CHECK_INT(read_with(sim, 34.0, &r), CT1780_OK);
    CHECK_DOUBLE(r.temp_c, 34.0); // the new reading, not the old one
    CHECK(dev.conv == CT1780_CONV_IDLE);
}

static void test_conversion_timeout(void) {
    owsim_dev_t *sim = add_ct1780(19);
    init();
    ct1780_reading_t r;
    CHECK_INT(read_with(sim, 30.0, &r), CT1780_OK);

    // Signals busy for longer than CT1780_CONVERSION_MS
    sim->conversion_ms = 2000;
    uint64_t before = fake_time_us;
    CHECK_INT(read_with(sim, 31.0, &r), CT1780_BUS_ERROR);
    uint64_t took_us = fake_time_us - before;
    CHECK(took_us >= CT1780_CONVERSION_MS * 1000ull);
    CHECK(took_us < (CT1780_CONVERSION_MS + CT1780_POLL_MS + 5) * 1000ull);
    CHECK(!dev.found);

    // Back to normal: the sensor is found again and read
    sim->conversion_ms = 72;
    fake_time_us += 2000 * 1000; // the slow conversion has finished
    CHECK_INT(read_with(sim, 32.0, &r), CT1780_OK);
    CHECK_DOUBLE(r.temp_c, 32.0);
}

static void test_busy_without_a_conversion(void) {
    owsim_dev_t *sim = add_ct1780(20);
    init();
    // Nothing started: not busy, and the bus isn't touched
    CHECK(!ct1780_busy(&dev, 0));
    // After a failed start, likewise
    sim->present = false;
    CHECK_INT(ct1780_start(&dev), CT1780_NO_DEVICE);
    CHECK(!ct1780_busy(&dev, 0));

    // A started conversion: busy until done, then done for good
    sim->present = true;
    CHECK_INT(ct1780_start(&dev), CT1780_OK);
    CHECK(dev.conv == CT1780_CONV_POLLING);
    CHECK(ct1780_busy(&dev, 0));
    fake_time_us += 80 * 1000;
    CHECK(!ct1780_busy(&dev, 80));
    CHECK(dev.conv == CT1780_CONV_DONE);
    CHECK(!ct1780_busy(&dev, 81));
    ct1780_reading_t r;
    CHECK_INT(ct1780_fetch(&dev, &r), CT1780_OK);
}

// A noise spike in the first read slot after Convert T, from a sensor that
// doesn't signal busy: it mustn't be taken for the busy signal, or every
// later reading would count as a missed command
static void test_glitch_not_taken_for_busy(void) {
    owsim_dev_t *sim = add_ct1780(21);
    sim->signals_busy = false;
    sim->glitch_converts = 1;
    init();
    ct1780_reading_t r;
    CHECK_INT(read_with(sim, 30.0, &r), CT1780_OK);
    CHECK_DOUBLE(r.temp_c, 30.0);
    CHECK(!dev.busy_seen);
    for (int i = 0; i < 5; i++) {
        CHECK_INT(read_with(sim, 31.0 + i, &r), CT1780_OK);
        CHECK_DOUBLE(r.temp_c, 31.0 + i);
    }
}

// A sensor that signalled busy and then stops: after CT1780_MISSED_LIMIT
// bus errors in a row it's read the timed way, rather than locked out
static void test_stops_signalling_busy(void) {
    owsim_dev_t *sim = add_ct1780(22);
    init();
    ct1780_reading_t r;
    CHECK_INT(read_with(sim, 30.0, &r), CT1780_OK);
    CHECK(dev.busy_seen);

    sim->signals_busy = false;
    for (int i = 0; i < CT1780_MISSED_LIMIT; i++) {
        CHECK_INT(read_with(sim, 31.0, &r), CT1780_BUS_ERROR);
    }
    CHECK(!dev.busy_seen);
    CHECK_INT(read_with(sim, 32.0, &r), CT1780_OK);
    CHECK_DOUBLE(r.temp_c, 32.0);
    CHECK_INT(read_with(sim, 33.0, &r), CT1780_OK);
    CHECK_DOUBLE(r.temp_c, 33.0);

    // It signals busy again: learned again
    sim->signals_busy = true;
    CHECK_INT(read_with(sim, 34.0, &r), CT1780_OK);
    CHECK(dev.busy_seen);
}

// One missed Convert T doesn't count towards the limit once the next one is
// answered: the count is of misses in a row
static void test_missed_count_resets(void) {
    owsim_dev_t *sim = add_ct1780(23);
    init();
    ct1780_reading_t r;
    CHECK_INT(read_with(sim, 30.0, &r), CT1780_OK);
    for (int i = 0; i < 2 * CT1780_MISSED_LIMIT; i++) {
        sim->ignore_converts = 1;
        CHECK_INT(read_with(sim, 31.0, &r), CT1780_BUS_ERROR);
        CHECK_INT(read_with(sim, 32.0, &r), CT1780_OK);
        CHECK(dev.busy_seen);
    }
}

// A caller that polls late isn't held to the time limit if the conversion
// has finished: the bus is asked first
static void test_late_poll_after_done(void) {
    owsim_dev_t *sim = add_ct1780(24);
    init();
    CHECK_INT(ct1780_start(&dev), CT1780_OK);
    CHECK(dev.conv == CT1780_CONV_POLLING);
    fake_time_us += 760 * 1000; // e.g. a slow USB host held up printing
    owsim_set_reading(sim, 35.0, 24.0, false, 0, 3);
    CHECK(!ct1780_busy(&dev, 760));
    CHECK(dev.conv == CT1780_CONV_DONE);
    ct1780_reading_t r;
    CHECK_INT(ct1780_fetch(&dev, &r), CT1780_OK);
    CHECK(dev.found);
}

static void test_swapped_sensor_learned_afresh(void) {
    owsim_dev_t *a = add_ct1780(15);
    init();
    ct1780_reading_t r;
    CHECK_INT(read_with(a, 30.0, &r), CT1780_OK);
    CHECK(dev.busy_seen);

    // Swap in a sensor with another ROM code, one that doesn't signal busy
    a->present = false;
    owsim_dev_t *b = add_ct1780(16);
    b->signals_busy = false;
    // The old sensor's address gets no answer
    CHECK_INT(read_with(b, 40.0, &r), CT1780_BUS_ERROR);
    // The new one is found, and isn't held to the old one's busy signal
    CHECK_INT(read_with(b, 41.0, &r), CT1780_OK);
    CHECK(dev.rom == b->rom);
    CHECK(!dev.busy_seen);
    CHECK_DOUBLE(r.temp_c, 41.0);
}

static void test_status_strings(void) {
    CHECK_STR(ct1780_status_str(CT1780_OK), "ok");
    CHECK_STR(ct1780_status_str(CT1780_NO_DEVICE), "no CT1780 found on the 1-Wire bus");
    CHECK_CONTAINS(ct1780_status_str(CT1780_BUS_ERROR), "bus error");
    CHECK_STR(ct1780_status_str(CT1780_PROBE_FAULT), "thermocouple fault");
    CHECK_STR(ct1780_status_str(CT1780_OUT_OF_RANGE), "reading out of range");
    CHECK_STR(ct1780_status_str((ct1780_status_t)99), "unknown");

    CHECK_STR(ct1780_fault_str(0), "no fault bits set");
    CHECK_STR(ct1780_fault_str(CT1780_FAULT_OPEN), "open circuit");
    CHECK_STR(ct1780_fault_str(CT1780_FAULT_SHORT_GND), "short to GND");
    CHECK_STR(ct1780_fault_str(CT1780_FAULT_SHORT_VCC), "short to VCC");
    CHECK_STR(ct1780_fault_str(CT1780_FAULT_OPEN | CT1780_FAULT_SHORT_VCC), "open circuit");
}

int main(void) {
    RUN_TEST(test_reads_a_temperature);
    RUN_TEST(test_temperature_decoding);
    RUN_TEST(test_cold_junction_and_dip_decoding);
    RUN_TEST(test_out_of_range);
    RUN_TEST(test_probe_fault);
    RUN_TEST(test_no_device);
#ifndef TEST_BITBANG
    RUN_TEST(test_no_pio_room);
#endif
    RUN_TEST(test_found_among_other_devices);
    RUN_TEST(test_search_limit);
    RUN_TEST(test_rom_with_bad_crc_ignored);
    RUN_TEST(test_scratchpad_crc_error);
    RUN_TEST(test_copies_must_match);
    RUN_TEST(test_stuck_low_bus);
    RUN_TEST(test_unplugged);
    RUN_TEST(test_missed_convert_detected);
    RUN_TEST(test_sensor_without_busy_signal);
    RUN_TEST(test_without_busy_signal_waits_the_full_time);
    RUN_TEST(test_slow_conversion_waited_for);
    RUN_TEST(test_conversion_timeout);
    RUN_TEST(test_busy_without_a_conversion);
    RUN_TEST(test_glitch_not_taken_for_busy);
    RUN_TEST(test_stops_signalling_busy);
    RUN_TEST(test_missed_count_resets);
    RUN_TEST(test_late_poll_after_done);
    RUN_TEST(test_swapped_sensor_learned_afresh);
    RUN_TEST(test_status_strings);
#ifdef TEST_BITBANG
    return test_report("ct1780 (bit-banged bus)");
#else
    return test_report(CT1780_CHECK_FAULT ? "ct1780" : "ct1780 (CT1780_CHECK_FAULT=0)");
#endif
}
