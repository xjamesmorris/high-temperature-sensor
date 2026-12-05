// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Tests for the 1-Wire buses (onewire.h) on the simulated bus: reset, byte
// transfer and the ROM search. Built twice:
//   - as is, for the Pico's PIO bus (ports/pico/onewire_pio.c on
//     lib/onewire_library), including the library's local out-of-bounds fix
//   - with -DTEST_BITBANG, for src/onewire_bitbang.c, whose waveform the fake
//     pin (fake_owpin.c) checks against the 1-Wire timing limits

#include <stdlib.h>
#include "onewire.h"
#include "fake_sdk.h"
#include "owsim.h"
#include "test.h"
#ifdef TEST_BITBANG
#include "fake_owpin.h"
#include "onewire_bitbang.h"
#else
#include "onewire_pio.h"
#endif

static onewire_t *ow;

static void test_setup(void) {
    fake_reset();
    owsim_clear();
#ifdef TEST_BITBANG
    fake_owpin_reset();
    ow = onewire_bitbang_bus();
#else
    ow = onewire_pio_init(pio0, 19);
#endif
    CHECK(ow != NULL);
}

// The order a search finds devices in: it takes the 0 branch first at each
// discrepancy, starting from bit 0, so the ROM codes come out sorted by their
// bit-reversed value
static uint64_t bit_reverse(uint64_t x) {
    uint64_t r = 0;
    for (int i = 0; i < 64; i++) {
        r = (r << 1) | ((x >> i) & 1);
    }
    return r;
}

static int search_order(const void *a, const void *b) {
    uint64_t ra = bit_reverse(*(const uint64_t *)a);
    uint64_t rb = bit_reverse(*(const uint64_t *)b);
    return ra < rb ? -1 : ra > rb;
}

static uint64_t lcg_state = 0x2545F4914F6CDD1Dull;
static uint64_t lcg_next(void) {
    lcg_state = lcg_state * 6364136223846793005ull + 1442695040888963407ull;
    return lcg_state;
}

static void test_crc8_reference_values(void) {
    // CRC-8/MAXIM check value, and the ROM code worked through in Maxim
    // application note 27
    CHECK_INT(owsim_crc8((const uint8_t *)"123456789", 9), 0xA1);
    const uint8_t an27[7] = {0x02, 0x1C, 0xB8, 0x01, 0x00, 0x00, 0x00};
    CHECK_INT(owsim_crc8(an27, 7), 0xA2);
    // bytes 02 1C B8 01 00 00 00 A2, family code first
    CHECK(owsim_rom(0x02, 0x01B81Cull) == 0xA200000001B81C02ull);
}

static void test_reset_presence(void) {
    CHECK(!onewire_reset(ow));
    owsim_dev_t *dev = owsim_add(owsim_rom(0x3B, 1));
    CHECK(onewire_reset(ow));
    dev->present = false;
    CHECK(!onewire_reset(ow));
}

static void test_read_rom_bytes(void) {
    uint64_t rom = owsim_rom(0x3B, 0x123456789ABCull);
    owsim_add(rom);
    CHECK(onewire_reset(ow));
    onewire_write(ow, ONEWIRE_READ_ROM);
    uint64_t got = 0;
    for (int i = 0; i < 8; i++) {
        got |= (uint64_t)onewire_read(ow) << (8 * i);
    }
    CHECK(got == rom);
    // Past the end of what the device sends, the bus reads high
    CHECK_INT(onewire_read(ow), 0xFF);
}

static void test_search_empty_bus(void) {
    uint64_t roms[4];
    CHECK_INT(onewire_search(ow, roms, 4), 0);
}

static void test_search_single_device(void) {
    uint64_t rom = owsim_rom(0x3B, 0xA5A5A5ull);
    owsim_add(rom);
    uint64_t roms[4] = {0};
    CHECK_INT(onewire_search(ow, roms, 4), 1);
    CHECK(roms[0] == rom);
}

static void test_search_finds_all_in_order(void) {
    enum { N = 12 };
    uint64_t want[N];
    const uint8_t families[] = {0x28, 0x3B, 0x10, 0x01, 0x22};
    for (int i = 0; i < N; i++) {
        want[i] = owsim_rom(families[i % 5], lcg_next() & 0xFFFFFFFFFFFFull);
        owsim_add(want[i]);
    }
    qsort(want, N, sizeof(want[0]), search_order);

    uint64_t roms[N + 4] = {0};
    CHECK_INT(onewire_search(ow, roms, N + 4), N);
    for (int i = 0; i < N; i++) {
        CHECK(roms[i] == want[i]);
    }
    CHECK(roms[N] == 0);

    // maxdevs 0 means no limit; NULL just counts
    CHECK_INT(onewire_search(ow, NULL, 0), N);
}

static void test_search_stops_at_maxdevs(void) {
    enum { N = 6 };
    uint64_t want[N];
    for (int i = 0; i < N; i++) {
        want[i] = owsim_rom(0x28, (uint64_t)i * 0x1111 + 7);
        owsim_add(want[i]);
    }
    qsort(want, N, sizeof(want[0]), search_order);
    uint64_t roms[3 + 1] = {0, 0, 0, 0x5A5A5A5A5A5A5A5Aull};
    CHECK_INT(onewire_search(ow, roms, 3), 3);
    for (int i = 0; i < 3; i++) {
        CHECK(roms[i] == want[i]);
    }
    CHECK(roms[3] == 0x5A5A5A5A5A5A5A5Aull);
}

static void test_search_codes_differing_in_one_bit(void) {
    // Discrepancies at the very first and very last bit of the ROM code
    uint64_t a = 0x0123456789ABCDEFull & ~1ull;
    uint64_t b = a | 1ull;
    uint64_t c = a | (1ull << 63);
    owsim_add(a);
    owsim_add(b);
    owsim_add(c);
    uint64_t roms[4] = {0};
    CHECK_INT(onewire_search(ow, roms, 4), 3);
    CHECK(roms[0] == a);
    CHECK(roms[1] == c);
    CHECK(roms[2] == b);
}

static void test_search_error_stays_in_bounds(void) {
    // A device that answers reset and then goes quiet makes the search read
    // (1, 1). The upstream PIO library then stored the ROM code at
    // romcodes[-2].
    owsim_dev_t *dev = owsim_add(owsim_rom(0x3B, 42));
    dev->mute = true;
    uint64_t guard[6];
    for (int i = 0; i < 6; i++) {
        guard[i] = 0xC0FFEEull + (uint64_t)i;
    }
    CHECK_INT(onewire_search(ow, &guard[2], 2), -1);
    for (int i = 0; i < 6; i++) {
        CHECK(guard[i] == 0xC0FFEEull + (uint64_t)i);
    }
}

static void test_byte_mode_restored_after_search(void) {
    uint64_t rom = owsim_rom(0x3B, 77);
    owsim_add(rom);
    uint64_t roms[2];
    CHECK_INT(onewire_search(ow, roms, 2), 1);
    // The PIO search runs the state machine 1 bit at a time; byte transfers
    // must work again afterwards
    CHECK(onewire_reset(ow));
    onewire_write(ow, ONEWIRE_READ_ROM);
    CHECK_INT(onewire_read(ow), 0x3B);
}

#ifdef TEST_BITBANG
static void test_bitbang_timing(void) {
    // A byte is 8 slots of 65-70 us, with interrupts off for at most the
    // 70 us from releasing a reset to sampling the presence pulse
    uint64_t rom = owsim_rom(0x3B, 99);
    owsim_add(rom);
    CHECK(onewire_reset(ow));
    CHECK_INT(fake_owpin_resets, 1);
    uint64_t start = fake_time_us;
    onewire_write(ow, ONEWIRE_READ_ROM);
    CHECK_INT(fake_owpin_slots, 8);
    CHECK(fake_time_us - start >= 8 * 65 && fake_time_us - start <= 8 * 70);
    start = fake_time_us;
    CHECK_INT(onewire_read(ow), 0x3B);
    CHECK_INT(fake_owpin_slots, 16);
    CHECK_INT(fake_time_us - start, 8 * 65);
    CHECK(fake_owpin_max_irq_off_us > 0 && fake_owpin_max_irq_off_us <= 70);
}
#endif

int main(void) {
    RUN_TEST(test_crc8_reference_values);
    RUN_TEST(test_reset_presence);
    RUN_TEST(test_read_rom_bytes);
    RUN_TEST(test_search_empty_bus);
    RUN_TEST(test_search_single_device);
    RUN_TEST(test_search_finds_all_in_order);
    RUN_TEST(test_search_stops_at_maxdevs);
    RUN_TEST(test_search_codes_differing_in_one_bit);
    RUN_TEST(test_search_error_stays_in_bounds);
    RUN_TEST(test_byte_mode_restored_after_search);
#ifdef TEST_BITBANG
    RUN_TEST(test_bitbang_timing);
    return test_report("onewire (bit-banged)");
#else
    return test_report("onewire (PIO)");
#endif
}
