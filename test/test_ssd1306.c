// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Tests for src/ssd1306.c against a fake SSD1306 on the fake I2C bus

#include <stdint.h>
#include "ssd1306.h"
#include "ssd1306_font.h"
#include "fake_sdk.h"
#include "test.h"

#define GLYPHS (sizeof(font) / 8)
#define ROWS   (SSD1306_HEIGHT / 8)

// What the init sequence must set for the panel size
#if SSD1306_HEIGHT == 64
#define MUX_RATIO 63
#define COM_PINS  0x12  // alternative COM pin configuration
#else
#define MUX_RATIO 31
#define COM_PINS  0x02  // sequential COM pin configuration
#endif

static void test_setup(void) {
    fake_reset();
}

static const uint8_t *glyph(int index) {
    return &font[index * 8];
}

// The frame as the display received it, after clear/draw/show
static const uint8_t *shown(void) {
    CHECK(ssd1306_show());
    return fake_oled_frame;
}

static int lit_bytes(const uint8_t *frame) {
    int n = 0;
    for (int i = 0; i < FAKE_OLED_FRAME_LEN; i++) {
        n += frame[i] != 0;
    }
    return n;
}

static void test_font_table(void) {
    // Blank, A-Z, 0-9, '.', '-', ':', degree sign
    CHECK_INT(GLYPHS, 1 + 26 + 10 + 4);
    for (int i = 0; i < 8; i++) {
        CHECK_INT(glyph(0)[i], 0);
    }
    // Every other glyph draws something, and no two are the same
    for (size_t i = 1; i < GLYPHS; i++) {
        bool any = false;
        for (int c = 0; c < 8; c++) {
            any = any || glyph((int)i)[c] != 0;
        }
        CHECK(any);
        for (size_t j = 1; j < i; j++) {
            CHECK(memcmp(glyph((int)i), glyph((int)j), 8) != 0);
        }
    }
}

static void test_init_sequence(void) {
    CHECK(ssd1306_init(fake_oled_i2c_write, SIZE_MAX));
    const uint8_t want[] = {
        0xAE, 0x20, 0x00, 0x40, 0xA1, 0xA8, MUX_RATIO, 0xC8, 0xD3, 0x00, 0xDA, COM_PINS,
        0xD5, 0x80, 0xD9, 0xF1, 0xDB, 0x30, 0x81, 0xFF, 0xA4, 0xA6, 0x8D, 0x14,
        0x2E, 0xAF,
    };
    CHECK_INT(fake_oled_ncmds, sizeof(want));
    CHECK(memcmp(fake_oled_cmds, want, sizeof(want)) == 0);
}

static void test_init_without_display(void) {
    fake_oled_present = false;
    CHECK(!ssd1306_init(fake_oled_i2c_write, SIZE_MAX));
    // A write that times out mid-sequence fails it too
    fake_oled_present = true;
    fake_i2c_fail_after = 5;
    CHECK(!ssd1306_init(fake_oled_i2c_write, SIZE_MAX));
    CHECK_INT(fake_oled_ncmds, 5);
}

static void test_show_sends_whole_frame(void) {
    CHECK(ssd1306_init(fake_oled_i2c_write, SIZE_MAX));
    fake_oled_ncmds = 0;
    ssd1306_clear();
    CHECK(ssd1306_show());
    const uint8_t want[] = {0x21, 0, 127, 0x22, 0, ROWS - 1};
    CHECK_INT(fake_oled_ncmds, sizeof(want));
    CHECK(memcmp(fake_oled_cmds, want, sizeof(want)) == 0);
    CHECK_INT(fake_oled_frames, 1);
    CHECK_INT(fake_oled_data_writes, 1); // in one transfer

    fake_oled_present = false;
    CHECK(!ssd1306_show());
    CHECK_INT(fake_oled_frames, 1);
}

// A bus with a transfer limit, e.g. the Arduino Wire library's 255 bytes: the
// frame goes in several transfers, each with its own control byte, and
// arrives intact
static void test_show_in_parts(void) {
    const size_t limits[] = {2, 17, 129, 255, 256, FAKE_OLED_FRAME_LEN, FAKE_OLED_FRAME_LEN + 1};
    for (size_t i = 0; i < sizeof(limits) / sizeof(limits[0]); i++) {
        size_t max = limits[i];
        fake_reset();
        fake_i2c_max_write = max;
        CHECK(ssd1306_init(fake_oled_i2c_write, max));
        ssd1306_clear();
        ssd1306_draw_string(0, 0, "ABCDEFGHIJKLMNOP");
        ssd1306_draw_string(8, ROWS - 1, "0123456789.-:^");
        uint8_t want[FAKE_OLED_FRAME_LEN];
        CHECK(ssd1306_show());
        memcpy(want, fake_oled_frame, sizeof(want));
        size_t chunk = max - 1;
        CHECK_INT(fake_oled_data_writes, (FAKE_OLED_FRAME_LEN + chunk - 1) / chunk);
        CHECK_INT(fake_oled_frames, 1);

        // The same frame as sent in one transfer, and the frame buffer
        // unchanged by the control bytes written into it: showing it again
        // sends the same
        fake_reset();
        CHECK(ssd1306_init(fake_oled_i2c_write, SIZE_MAX));
        CHECK(ssd1306_show());
        CHECK(memcmp(fake_oled_frame, want, sizeof(want)) == 0);
        CHECK(memcmp(&want[0], glyph(1), 8) == 0);
        CHECK(memcmp(&want[(ROWS - 1) * 128 + 8], glyph(27), 8) == 0);
    }

    // A failure part way through fails the show
    fake_reset();
    fake_i2c_max_write = 129;
    CHECK(ssd1306_init(fake_oled_i2c_write, 129));
    fake_i2c_fail_after = 6 + 2; // the address commands, then two parts
    CHECK(!ssd1306_show());
    CHECK_INT(fake_oled_data_writes, 2);
}

static void test_draw_string_places_glyphs(void) {
    CHECK(ssd1306_init(fake_oled_i2c_write, SIZE_MAX));
    ssd1306_clear();
    ssd1306_draw_string(0, 0, "A");
    ssd1306_draw_string(16, 2, "Z9");
    const uint8_t *f = shown();
    CHECK(memcmp(&f[0], glyph(1), 8) == 0);
    CHECK(memcmp(&f[2 * 128 + 16], glyph(26), 8) == 0);
    CHECK(memcmp(&f[2 * 128 + 24], glyph(27 + 9), 8) == 0);
    CHECK_INT(lit_bytes(f), 7 + 7 + 6);

    ssd1306_clear();
    CHECK_INT(lit_bytes(shown()), 0);
}

static void test_character_mapping(void) {
    CHECK(ssd1306_init(fake_oled_i2c_write, SIZE_MAX));
    ssd1306_clear();
    ssd1306_draw_string(0, 0, "abc");
    ssd1306_draw_string(0, 1, "ABC");
    ssd1306_draw_string(0, 2, ".-:^");
    ssd1306_draw_string(0, 3, " %#");
    const uint8_t *f = shown();
    // Lower case is drawn as upper case
    CHECK(memcmp(&f[0], &f[128], 24) == 0);
    CHECK(memcmp(&f[2 * 128], glyph(37), 8) == 0);
    CHECK(memcmp(&f[2 * 128 + 8], glyph(38), 8) == 0);
    CHECK(memcmp(&f[2 * 128 + 16], glyph(39), 8) == 0);
    CHECK(memcmp(&f[2 * 128 + 24], glyph(40), 8) == 0);
    // Space and anything unsupported is blank
    for (int i = 0; i < 128; i++) {
        CHECK_INT(f[3 * 128 + i], 0);
    }
}

static void test_draw_string_clips(void) {
    CHECK(ssd1306_init(fake_oled_i2c_write, SIZE_MAX));
    ssd1306_clear();
    // 17 characters from x=0: the 16 that fit are drawn, no more
    ssd1306_draw_string(0, 0, "88888888888888888");
    // Starting off either edge or outside the rows draws nothing
    ssd1306_draw_string(121, 1, "8");
    ssd1306_draw_string(-1, 1, "8");
    ssd1306_draw_string(0, -1, "8");
    ssd1306_draw_string(0, ROWS, "8");
    const uint8_t *f = shown();
    for (int x = 0; x < 128; x += 8) {
        CHECK(memcmp(&f[x], glyph(35), 8) == 0);
    }
    CHECK_INT(lit_bytes(f), 16 * 7);

    // The last cell that fits
    ssd1306_clear();
    ssd1306_draw_string(120, ROWS - 1, "8");
    f = shown();
    CHECK(memcmp(&f[(ROWS - 1) * 128 + 120], glyph(35), 8) == 0);
    CHECK_INT(lit_bytes(f), 7);
}

// Undo the 2x stretch of ncols glyph columns (2 * ncols pixels) of a
// character cell; false if it isn't an exact 2x copy
static bool unstretch_cols(const uint8_t *frame, int row, int x, uint8_t out[8], int ncols) {
    for (int col = 0; col < ncols; col++) {
        for (int rep = 0; rep < 2; rep++) {
            uint16_t big = (uint16_t)(frame[row * 128 + x + 2 * col + rep] |
                                      frame[(row + 1) * 128 + x + 2 * col + rep] << 8);
            uint8_t small = 0;
            for (int i = 0; i < 8; i++) {
                int lo = (big >> (2 * i)) & 1, hi = (big >> (2 * i + 1)) & 1;
                if (lo != hi) {
                    return false;
                }
                small |= (uint8_t)(lo << i);
            }
            if (rep == 1 && small != out[col]) {
                return false;
            }
            out[col] = small;
        }
    }
    return true;
}

// The same for a whole 16x16 cell, all 8 glyph columns
static bool unstretch(const uint8_t *frame, int row, int x, uint8_t out[8]) {
    return unstretch_cols(frame, row, x, out, 8);
}

static void test_draw_string_2x(void) {
    CHECK(ssd1306_init(fake_oled_i2c_write, SIZE_MAX));
    ssd1306_clear();
    ssd1306_draw_string_2x(0, 1, "8.");
    const uint8_t *f = shown();
    uint8_t g[8];
    CHECK(unstretch(f, 1, 0, g));
    CHECK(memcmp(g, glyph(35), 8) == 0);
    CHECK(unstretch(f, 1, 16, g));
    CHECK(memcmp(g, glyph(37), 8) == 0);
    // '.' is 0x60 in columns 3-4: bits 5-6 stretch to bits 10-13, all in
    // the lower page
    CHECK_INT(f[1 * 128 + 16 + 6], 0x00);
    CHECK_INT(f[2 * 128 + 16 + 6], 0x3C);
    CHECK_INT(f[2 * 128 + 16 + 9], 0x3C);
    // The other rows untouched
    for (int i = 0; i < ROWS * 128; i++) {
        if (i / 128 != 1 && i / 128 != 2) {
            CHECK_INT(f[i], 0);
        }
    }
}

static void test_draw_string_2x_clips(void) {
    CHECK(ssd1306_init(fake_oled_i2c_write, SIZE_MAX));
    ssd1306_clear();
    ssd1306_draw_string_2x(0, 0, "888888888"); // 9: one too many
    ssd1306_draw_string_2x(0, ROWS - 1, "8");   // needs one row too many
    ssd1306_draw_string_2x(113, 2, "8");        // past the right edge
    ssd1306_draw_string_2x(-16, 2, "8");
    const uint8_t *f = shown();
    uint8_t g[8];
    for (int x = 0; x < 128; x += 16) {
        CHECK(unstretch(f, 0, x, g));
        CHECK(memcmp(g, glyph(35), 8) == 0);
    }
    for (int i = 2 * 128; i < ROWS * 128; i++) {
        CHECK_INT(f[i], 0);
    }
}

static void test_draw_string_2x_condensed(void) {
    CHECK_INT(ssd1306_width_2x_condensed(""), 0);
    CHECK_INT(ssd1306_width_2x_condensed("H"), 14);
    CHECK_INT(ssd1306_width_2x_condensed("H H"), 35);
    CHECK_INT(ssd1306_width_2x_condensed("HT SENSOR"), 125);

    CHECK(ssd1306_init(fake_oled_i2c_write, SIZE_MAX));
    ssd1306_clear();
    ssd1306_draw_string_2x_condensed(1, 0, "HT SENSOR");
    const uint8_t *f = shown();
    // 15 pixels per letter, 6 for the space: font indexes of H T S E N S O R
    static const struct { int x, index; } want[] = {
        {1, 8}, {16, 20}, {37, 19}, {52, 5}, {67, 14}, {82, 19}, {97, 15}, {112, 18},
    };
    bool lit[128] = {false};
    for (size_t i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
        uint8_t g[8];
        CHECK(unstretch_cols(f, 0, want[i].x, g, 7));
        CHECK(memcmp(g, glyph(want[i].index), 7) == 0);
        for (int x = want[i].x; x < want[i].x + 14; x++) {
            lit[x] = true;
        }
    }
    // Gaps, the space and the margins blank; rows 2 on untouched
    for (int x = 0; x < 128; x++) {
        if (!lit[x]) {
            CHECK_INT(f[x], 0);
            CHECK_INT(f[128 + x], 0);
        }
    }
    for (int i = 2 * 128; i < ROWS * 128; i++) {
        CHECK_INT(f[i], 0);
    }
}

static void test_draw_string_2x_condensed_clips(void) {
    CHECK(ssd1306_init(fake_oled_i2c_write, SIZE_MAX));
    ssd1306_clear();
    ssd1306_draw_string_2x_condensed(0, 0, "HHHHHHHHH");   // 134 pixels
    ssd1306_draw_string_2x_condensed(4, 0, "HT SENSOR");   // 125, from x=4
    ssd1306_draw_string_2x_condensed(-1, 0, "H");
    ssd1306_draw_string_2x_condensed(0, ROWS - 1, "H");    // needs one row too many
    ssd1306_draw_string_2x_condensed(0, -1, "H");
    const uint8_t *f = shown();
    for (int i = 0; i < ROWS * 128; i++) {
        CHECK_INT(f[i], 0);
    }
}

int main(void) {
    RUN_TEST(test_font_table);
    RUN_TEST(test_init_sequence);
    RUN_TEST(test_init_without_display);
    RUN_TEST(test_show_sends_whole_frame);
    RUN_TEST(test_show_in_parts);
    RUN_TEST(test_draw_string_places_glyphs);
    RUN_TEST(test_character_mapping);
    RUN_TEST(test_draw_string_clips);
    RUN_TEST(test_draw_string_2x);
    RUN_TEST(test_draw_string_2x_clips);
    RUN_TEST(test_draw_string_2x_condensed);
    RUN_TEST(test_draw_string_2x_condensed_clips);
    return test_report(SSD1306_HEIGHT == 32 ? "ssd1306" : "ssd1306 (SSD1306_HEIGHT=64)");
}
