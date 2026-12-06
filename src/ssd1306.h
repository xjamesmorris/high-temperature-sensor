/**
 * Copyright (c) 2021 Raspberry Pi (Trading) Ltd.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

// Minimal driver for an SSD1306 128x32 or 128x64 OLED on I2C (e.g. Adafruit
// PiOLED, Elegoo 0.96" I2C OLED), based on the pico-examples i2c/ssd1306_i2c
// example

#ifndef HT_SSD1306_H
#define HT_SSD1306_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SSD1306_WIDTH    128

// 32 for a 128x32 display, 64 for a 128x64 one
#ifndef SSD1306_HEIGHT
#define SSD1306_HEIGHT   32
#endif
#if SSD1306_HEIGHT != 32 && SSD1306_HEIGHT != 64
#error "SSD1306_HEIGHT must be 32 or 64"
#endif

// 8-pixel text rows (the controller's pages)
#define SSD1306_ROWS     (SSD1306_HEIGHT / 8)

// 0x3D on modules set to the SSD1306's other address
#ifndef SSD1306_I2C_ADDR
#define SSD1306_I2C_ADDR 0x3C
#endif

// Writes len bytes to the I2C device at addr in one transfer; false on error
typedef bool (*ssd1306_write_fn)(uint8_t addr, const uint8_t *src, size_t len);

// Send the init sequence and turn the display on. Transfers go through write,
// at most max_write bytes each, on an I2C bus that is already set up.
// max_write must be at least 2. Returns false if the display doesn't respond.
bool ssd1306_init(ssd1306_write_fn write, size_t max_write);

// Clear the frame buffer
void ssd1306_clear(void);

// Draw text into the frame buffer using an 8x8 font. Available characters
// are A-Z, 0-9, '.', '-', ':' and '^' (drawn as a degree sign): lower case is
// drawn as upper case, anything else as a space.
// row is the 8-pixel text row, 0 to SSD1306_ROWS - 1.
void ssd1306_draw_string(int x, int row, const char *str);

// As ssd1306_draw_string, but at double size: 16x16 pixels per character,
// covering text rows row and row + 1. At most 8 characters fit across.
void ssd1306_draw_string_2x(int x, int row, const char *str);

// As ssd1306_draw_string_2x, but condensed so 9 characters fit across, e.g.
// "HT SENSOR": each glyph's blank 8th column is left out, giving 15 pixels
// per character (14, then a 1-pixel gap) and 6 per space. Draws nothing
// unless all of str fits.
void ssd1306_draw_string_2x_condensed(int x, int row, const char *str);

// Width in pixels of str as ssd1306_draw_string_2x_condensed draws it
int ssd1306_width_2x_condensed(const char *str);

// Copy the frame buffer to the display. Returns false on an I2C error.
bool ssd1306_show(void);

#endif
