# Copyright (C) 2026 James Morris <jmorris@namei.org>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Host tests for ht-sensor: the portable firmware (src/) and the Pico port
# (ports/pico/) built for this computer against a fake Pico SDK (fake/,
# fake_sdk.c) and a simulated 1-Wire bus (owsim.c), with UBSan. The
# bit-banged 1-Wire bus the Arduino port uses runs on a fake pin that checks
# its timing (fake_owpin.c).
#
#   make -C test          build and run every test
#   make -C test clean
#   make -C test SANITIZE=-fsanitize=address,undefined
#                         add AddressSanitizer, where it works (it hangs at
#                         startup with Apple clang 17)
#   make -C test SANITIZE=  without sanitizers

CC ?= cc
SANITIZE ?= -fsanitize=undefined
SANITIZE_OPTS = -fno-sanitize-recover=all -fno-omit-frame-pointer
CFLAGS ?= -g -O1
WARN = -std=c11 -Wall -Wextra -Werror
CPPFLAGS = -D_POSIX_C_SOURCE=200809L -DHT_SENSOR_VERSION='"dev"' \
           -Ifake -I../src -I../ports/pico -I../lib/onewire_library
LDLIBS = -lm

B = build
SRC = ../src
PICO = ../ports/pico

# The Pico's PIO 1-Wire bus, and the rest of the Pico port
PIO_BUS = $(PICO)/onewire_pio.c ../lib/onewire_library/onewire_library.c
PICO_PORT = $(PICO)/hal_pico.c $(PIO_BUS)
# The bit-banged 1-Wire bus on the fake pin
BITBANG_BUS = $(SRC)/onewire_bitbang.c fake_owpin.c

TESTS = $(B)/test_onewire $(B)/test_onewire_bitbang \
        $(B)/test_ct1780 $(B)/test_ct1780_nofault $(B)/test_ct1780_bitbang \
        $(B)/test_ssd1306 $(B)/test_ssd1306_64 $(B)/test_main $(B)/test_main_64

FAKES = fake_sdk.c owsim.c
HEADERS = $(wildcard fake/*.h fake/*/*.h *.h $(SRC)/*.h $(PICO)/*.h ../lib/onewire_library/*.h)

ALL_CFLAGS = $(CFLAGS) $(WARN) $(SANITIZE) $(if $(SANITIZE),$(SANITIZE_OPTS))

.PHONY: check clean
check: $(TESTS)
	@for t in $(TESTS); do ./$$t || exit 1; done

$(B):
	mkdir -p $(B)

$(B)/test_onewire: test_onewire.c $(PIO_BUS) $(FAKES) $(HEADERS) | $(B)
	$(CC) $(CPPFLAGS) $(ALL_CFLAGS) -o $@ test_onewire.c $(PIO_BUS) $(FAKES) $(LDLIBS)

$(B)/test_onewire_bitbang: test_onewire.c $(BITBANG_BUS) $(FAKES) $(HEADERS) | $(B)
	$(CC) $(CPPFLAGS) -DTEST_BITBANG $(ALL_CFLAGS) -o $@ test_onewire.c $(BITBANG_BUS) $(FAKES) $(LDLIBS)

$(B)/test_ct1780: test_ct1780.c $(SRC)/ct1780.c $(PICO_PORT) $(FAKES) $(HEADERS) | $(B)
	$(CC) $(CPPFLAGS) $(ALL_CFLAGS) -o $@ test_ct1780.c $(SRC)/ct1780.c $(PICO_PORT) $(FAKES) $(LDLIBS)

# The same tests with the fault flag check turned off
$(B)/test_ct1780_nofault: test_ct1780.c $(SRC)/ct1780.c $(PICO_PORT) $(FAKES) $(HEADERS) | $(B)
	$(CC) $(CPPFLAGS) -DCT1780_CHECK_FAULT=0 $(ALL_CFLAGS) -o $@ test_ct1780.c $(SRC)/ct1780.c $(PICO_PORT) $(FAKES) $(LDLIBS)

# And on the bit-banged bus
$(B)/test_ct1780_bitbang: test_ct1780.c $(SRC)/ct1780.c $(BITBANG_BUS) $(FAKES) $(HEADERS) | $(B)
	$(CC) $(CPPFLAGS) -DTEST_BITBANG $(ALL_CFLAGS) -o $@ test_ct1780.c $(SRC)/ct1780.c $(BITBANG_BUS) $(FAKES) $(LDLIBS)

$(B)/test_ssd1306: test_ssd1306.c $(SRC)/ssd1306.c $(FAKES) $(HEADERS) | $(B)
	$(CC) $(CPPFLAGS) $(ALL_CFLAGS) -o $@ test_ssd1306.c $(SRC)/ssd1306.c $(FAKES) $(LDLIBS)

# The same tests for a 128x64 display (OLED_HEIGHT=64 in CMake)
$(B)/test_ssd1306_64: test_ssd1306.c $(SRC)/ssd1306.c $(FAKES) $(HEADERS) | $(B)
	$(CC) $(CPPFLAGS) -DSSD1306_HEIGHT=64 $(ALL_CFLAGS) -o $@ test_ssd1306.c $(SRC)/ssd1306.c $(FAKES) $(LDLIBS)

# test_main.c #includes app.c
MAIN_SRCS = $(SRC)/ct1780.c $(SRC)/ssd1306.c $(PICO_PORT)
$(B)/test_main: test_main.c $(SRC)/app.c $(MAIN_SRCS) $(FAKES) $(HEADERS) | $(B)
	$(CC) $(CPPFLAGS) $(ALL_CFLAGS) -o $@ test_main.c $(MAIN_SRCS) $(FAKES) $(LDLIBS)

$(B)/test_main_64: test_main.c $(SRC)/app.c $(MAIN_SRCS) $(FAKES) $(HEADERS) | $(B)
	$(CC) $(CPPFLAGS) -DSSD1306_HEIGHT=64 $(ALL_CFLAGS) -o $@ test_main.c $(MAIN_SRCS) $(FAKES) $(LDLIBS)

clean:
	rm -rf $(B)
