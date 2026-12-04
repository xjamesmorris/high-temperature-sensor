/**
 * Copyright (c) 2021 Raspberry Pi (Trading) Ltd.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <ctype.h>
#include <string.h>
#include "ssd1306.h"
#include "ssd1306_font.h"

#define BUF_LEN (SSD1306_WIDTH * SSD1306_ROWS)

// Stops a stuck bus from hanging the program
#define TIMEOUT_PER_CHAR_US 1000

static i2c_inst_t *oled_i2c;

// The frame buffer is preceded by the 0x40 control byte ("data follows") so
// the whole frame can be sent in a single I2C transfer
static uint8_t tx_buf[1 + BUF_LEN] = {0x40};
static uint8_t *const framebuf = &tx_buf[1];

static bool write_bytes(const uint8_t *src, size_t len) {
    int n = i2c_write_timeout_per_char_us(oled_i2c, SSD1306_I2C_ADDR, src, len, false, TIMEOUT_PER_CHAR_US);
    return n == (int)len;
}

static bool send_cmds(const uint8_t *cmds, size_t count) {
    for (size_t i = 0; i < count; i++) {
        // Control byte 0x80: a single command byte follows
        uint8_t buf[2] = {0x80, cmds[i]};
        if (!write_bytes(buf, sizeof(buf))) {
            return false;
        }
    }
    return true;
}

bool ssd1306_init(i2c_inst_t *i2c) {
    oled_i2c = i2c;

    static const uint8_t cmds[] = {
        0xAE,                   // display off
        0x20, 0x00,             // horizontal addressing mode
        0x40,                   // display start line 0
        0xA1,                   // segment re-map: column 127 is SEG0
        0xA8, SSD1306_HEIGHT - 1, // multiplex ratio
        0xC8,                   // COM scan direction: COM[N-1] to COM0
        0xD3, 0x00,             // no display offset
        // COM pins config: sequential on 128x32 panels, alternative on
        // 128x64 ones
        0xDA, SSD1306_HEIGHT == 64 ? 0x12 : 0x02,
        0xD5, 0x80,             // clock divide ratio / oscillator frequency
        0xD9, 0xF1,             // pre-charge period (internal VCC)
        0xDB, 0x30,             // VCOMH deselect level
        0x81, 0xFF,             // contrast
        0xA4,                   // display follows RAM content
        0xA6,                   // normal (not inverted) display
        0x8D, 0x14,             // enable charge pump
        0x2E,                   // stop scrolling
        0xAF,                   // display on
    };
    return send_cmds(cmds, sizeof(cmds));
}

void ssd1306_clear(void) {
    memset(framebuf, 0, BUF_LEN);
}

static int font_index(char c) {
    c = (char)toupper((unsigned char)c);
    if (c >= 'A' && c <= 'Z') {
        return c - 'A' + 1;
    }
    if (c >= '0' && c <= '9') {
        return c - '0' + 27;
    }
    switch (c) {
    case '.': return 37;
    case '-': return 38;
    case ':': return 39;
    case '^': return 40; // degree sign
    default:  return 0;  // blank
    }
}

void ssd1306_draw_string(int x, int row, const char *str) {
    if (row < 0 || row >= SSD1306_ROWS) {
        return;
    }
    for (; *str && x >= 0 && x <= SSD1306_WIDTH - 8; str++, x += 8) {
        memcpy(&framebuf[row * SSD1306_WIDTH + x], &font[font_index(*str) * 8], 8);
    }
}

// Double each bit of an 8-pixel glyph column into a 16-pixel column
static uint16_t stretch_column(uint8_t bits) {
    uint16_t out = 0;
    for (int i = 0; i < 8; i++) {
        if (bits & (1u << i)) {
            out |= (uint16_t)(3u << (2 * i));
        }
    }
    return out;
}

void ssd1306_draw_string_2x(int x, int row, const char *str) {
    if (row < 0 || row + 1 >= SSD1306_ROWS) {
        return;
    }
    uint8_t *top = &framebuf[row * SSD1306_WIDTH];
    uint8_t *bottom = &framebuf[(row + 1) * SSD1306_WIDTH];
    for (; *str && x >= 0 && x <= SSD1306_WIDTH - 16; str++, x += 16) {
        const uint8_t *glyph = &font[font_index(*str) * 8];
        for (int col = 0; col < 8; col++) {
            uint16_t big = stretch_column(glyph[col]);
            for (int rep = 0; rep < 2; rep++) {
                top[x + 2 * col + rep] = (uint8_t)(big & 0xff);
                bottom[x + 2 * col + rep] = (uint8_t)(big >> 8);
            }
        }
    }
}

bool ssd1306_show(void) {
    static const uint8_t cmds[] = {
        0x21, 0, SSD1306_WIDTH - 1, // column address range
        0x22, 0, SSD1306_ROWS - 1,  // page address range
    };
    return send_cmds(cmds, sizeof(cmds)) && write_bytes(tx_buf, sizeof(tx_buf));
}
