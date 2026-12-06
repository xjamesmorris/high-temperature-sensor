// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Tests for src/app.c: the console, logging, status notices, the OLED
// screens, and a whole boot through app_setup() and app_loop(), on the Pico
// port (ports/pico) and the simulated hardware.
//
// app.c is #included so its static functions and state can be reached. The
// fake watchdog_update() longjmps out of the endless loop after a set number
// of ticks.

#include <setjmp.h>
#include <unistd.h>

#include "app.c"

#include "fake_sdk.h"
#include "owsim.h"
#include "ssd1306_font.h"
#include "test.h"

// ---- harness ----

static void reset_state(void) {
    fake_reset();
    owsim_clear();
    memset(&sensor, 0, sizeof(sensor));
    ow_bus = NULL;
    next_tick_ms = 0;
    announced_rom = 0;
    oled_ok = false;
    next_oled_init_s = 0;
    watchdog_reset = false;
    sampled = false;
    last_status = CT1780_OK;
    have_reading = false;
    memset(&last_reading, 0, sizeof(last_reading));
    last_reading_status = CT1780_OK;
    log_interval_s = LOG_INTERVAL_S;
    next_log_s = 0;
    memset(cmd_line, 0, sizeof(cmd_line));
    cmd_len = 0;
    echo_open = false;
}

static void test_setup(void) {
    reset_state();
}

// Capture what the firmware prints on stdout
static FILE *capture_file;
static int saved_stdout = -1;
static char *captured;

static void capture_start(void) {
    fflush(stdout);
    capture_file = tmpfile();
    saved_stdout = dup(STDOUT_FILENO);
    dup2(fileno(capture_file), STDOUT_FILENO);
}

static const char *capture_end(void) {
    fflush(stdout);
    dup2(saved_stdout, STDOUT_FILENO);
    close(saved_stdout);
    fseek(capture_file, 0, SEEK_END);
    long len = ftell(capture_file);
    fseek(capture_file, 0, SEEK_SET);
    free(captured);
    captured = malloc((size_t)len + 1);
    size_t got = fread(captured, 1, (size_t)len, capture_file);
    captured[got] = '\0';
    fclose(capture_file);
    return captured;
}

// Run a console command line and return what it printed
static const char *run_command(const char *line) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%s", line);
    capture_start();
    handle_command(buf);
    return capture_end();
}

// Feed console input, poll once, and return what was printed
static const char *type(const char *input) {
    fake_console_input(input);
    capture_start();
    poll_serial();
    return capture_end();
}

static owsim_dev_t *plug_sensor(uint64_t serial, double temp_c) {
    owsim_dev_t *sim = owsim_add(owsim_rom(CT1780_FAMILY_CODE, serial));
    sim->signals_busy = true;
    owsim_set_reading(sim, temp_c, 24.0, false, 0, 3);
    return sim;
}

// What app_setup() does to the hardware before the main loop
static void init_hardware(void) {
    ow_bus = hal_onewire_init();
    CHECK(ow_bus != NULL);
    ct1780_init(&sensor, ow_bus);
    hal_i2c_init(OLED_I2C_BAUD);
    oled_ok = oled_try_init();
}

static const char *run_tick(uint32_t t) {
    fake_time_us = (uint64_t)t * 1000000;
    capture_start();
    tick(t);
    return capture_end();
}

// Boot and run the main loop until its watchdog_update() number `ticks`
// (setup's own don't count). Returns 1 if it got there, 2 if it panicked.
static int run_firmware(int ticks, const char **out) {
    static jmp_buf env;
    fake_exit = &env;
    fake_exit_after_updates = -1;
    capture_start();
    int how = setjmp(env);
    if (how == 0) {
        app_setup();
        fake_watchdog_updates = 0;
        fake_exit_after_updates = ticks;
        while (true) {
            app_loop();
        }
    }
    *out = capture_end();
    fake_exit = NULL;
    return how;
}

static int count(const char *hay, const char *needle) {
    int n = 0;
    for (const char *p = hay; (p = strstr(p, needle)) != NULL; p += strlen(needle)) {
        n++;
    }
    return n;
}

static void rom_str(char *buf, size_t len, uint64_t rom) {
    size_t used = 0;
    for (int b = 0; b < 8; b++) {
        used += (size_t)snprintf(buf + used, len - used, "%02X%s",
                                 (unsigned)(uint8_t)(rom >> (8 * b)), b < 7 ? ":" : "");
    }
}

// ---- reading the OLED ----

static int glyph_index(char c) {
    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }
    const char *chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:^";
    const char *p = strchr(chars, c);
    return (c != '\0' && p != NULL) ? (int)(p - chars) + 1 : 0;
}

// Does the frame show text centered on the given text row(s), at single or
// double size, with those rows otherwise blank?
static bool frame_shows(const uint8_t *frame, int row, const char *text, int scale) {
    uint8_t want[2 * 128];
    memset(want, 0, sizeof(want));
    int len = (int)strlen(text);
    int x = (128 - 8 * scale * len) / 2;
    for (int i = 0; i < len; i++) {
        const uint8_t *g = &font[glyph_index(text[i]) * 8];
        for (int col = 0; col < 8; col++) {
            if (scale == 1) {
                want[x + 8 * i + col] = g[col];
                continue;
            }
            uint32_t big = 0;
            for (int bit = 0; bit < 8; bit++) {
                if (g[col] & (1u << bit)) {
                    big |= 3u << (2 * bit);
                }
            }
            for (int rep = 0; rep < 2; rep++) {
                want[x + 16 * i + 2 * col + rep] = (uint8_t)big;
                want[128 + x + 16 * i + 2 * col + rep] = (uint8_t)(big >> 8);
            }
        }
    }
    bool ok = memcmp(&frame[row * 128], want, (size_t)(128 * scale)) == 0;
    if (!ok) {
        fprintf(stderr, "  OLED rows %d-%d don't show \"%s\"\n", row, row + scale - 1, text);
    }
    return ok;
}

static bool row_blank(const uint8_t *frame, int row) {
    for (int i = 0; i < 128; i++) {
        if (frame[row * 128 + i]) {
            return false;
        }
    }
    return true;
}

// The build line, from test/fake/build_info.h and the fake SDK's defines
#if SSD1306_HEIGHT == 64
#define BUILD_LINE "# build: commit 0123abc-dirty, pico2 rp2350-riscv, 128x64 SSD1306 OLED, Pico SDK 2.3.1\n"
#else
#define BUILD_LINE "# build: commit 0123abc-dirty, pico2 rp2350-riscv, 128x32 SSD1306 OLED, Pico SDK 2.3.1\n"
#endif

// How the console names the display
#if SSD1306_HEIGHT == 64
#define OLED_NAME "128x64 SSD1306 OLED"
#else
#define OLED_NAME "128x32 SSD1306 OLED"
#endif

// Where the screens go: centred top to bottom
#if SSD1306_HEIGHT == 64
#define LIVE_ROW   3    // double size in rows 3-4 of 8
#else
#define BANNER_ROW 0    // four lines in rows 0-3
#define LIVE_ROW   1
#endif

// The live screen: just the text, double size, every other row blank
static bool live_screen_shows(const char *text) {
    if (!frame_shows(fake_oled_frame, LIVE_ROW, text, 2)) {
        return false;
    }
    for (int row = 0; row < SSD1306_HEIGHT / 8; row++) {
        if (row != LIVE_ROW && row != LIVE_ROW + 1 && !row_blank(fake_oled_frame, row)) {
            return false;
        }
    }
    return true;
}

// ---- tests ----

static void test_next_log_after(void) {
    log_interval_s = 5;
    CHECK_INT(next_log_after(0), 5);
    CHECK_INT(next_log_after(4), 5);
    CHECK_INT(next_log_after(5), 10);
    CHECK_INT(next_log_after(6), 10);
    log_interval_s = 1;
    CHECK_INT(next_log_after(7), 8);
    log_interval_s = 3600;
    CHECK_INT(next_log_after(0), 3600);
    CHECK_INT(next_log_after(3600), 7200);
}

static void test_format_hms(void) {
    char buf[16];
    format_hms(buf, sizeof(buf), 0);
    CHECK_STR(buf, "0:00:00");
    format_hms(buf, sizeof(buf), 59);
    CHECK_STR(buf, "0:00:59");
    format_hms(buf, sizeof(buf), 3661);
    CHECK_STR(buf, "1:01:01");
    format_hms(buf, sizeof(buf), 360000);
    CHECK_STR(buf, "100:00:00");
    format_hms(buf, sizeof(buf), UINT32_MAX);
    CHECK_STR(buf, "1193046:28:15");
}

static void test_interval_command(void) {
    fake_time_us = 12 * 1000000ull;
    CHECK_STR(run_command("i 10"), "# interval 10 s\n");
    CHECK_INT(log_interval_s, 10);
    CHECK_INT(next_log_s, 20); // lines stay on multiples of the interval

    CHECK_STR(run_command("I 7"), "# interval 7 s\n");
    CHECK_INT(log_interval_s, 7);
    CHECK_STR(run_command("i30"), "# interval 30 s\n");
    CHECK_STR(run_command("  interval \t 3600 "), "# interval 3600 s\n");
    CHECK_STR(run_command("i 1"), "# interval 1 s\n");
    CHECK_INT(log_interval_s, 1);

    CHECK_STR(run_command("i"), "# interval 1 s\n");
    CHECK_STR(run_command("interval"), "# interval 1 s\n");
}

static void test_interval_command_rejects_bad_values(void) {
    log_interval_s = 5;
    next_log_s = 10;
    const char *bad[] = {"i 0", "i 3601", "i -5", "i abc", "i 5x", "i 5.5",
                         "i 99999999999999999999", "i0"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK_STR(run_command(bad[i]), "# usage: i <seconds>, 1-3600\n");
    }
    CHECK_INT(log_interval_s, 5);
    CHECK_INT(next_log_s, 10);
}

static void test_unknown_and_empty_commands(void) {
    CHECK_STR(run_command("frob 3"), "# unknown command 'frob', '?' for help\n");
    CHECK_STR(run_command("ix"), "# unknown command 'ix', '?' for help\n");
    CHECK_STR(run_command(""), "");
    CHECK_STR(run_command(" \t "), "");
}

static void check_comment_lines(const char *out) {
    // Everything but data is a '#' line, so a captured log stays CSV
    const char *line = out;
    while (*line) {
        CHECK(line[0] == '#');
        const char *nl = strchr(line, '\n');
        CHECK(nl != NULL);
        if (nl == NULL) {
            break;
        }
        line = nl + 1;
    }
}

static void test_help_command(void) {
    const char *names[] = {"?", "h", "help", "HELP"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        const char *out = run_command(names[i]);
        CHECK_CONTAINS(out, "# ht-sensor dev: DFRobot Gravity CT1780 K-type thermocouple logger\n"
                            BUILD_LINE);
        CHECK_CONTAINS(out, "# sensor not found: check the wiring (see README)\n");
        CHECK_CONTAINS(out, "# commands: 'i <secs>' sets the log interval (1-3600), '?' shows this status\n");
        check_comment_lines(out);
    }
}

static void test_help_shows_last_reading(void) {
    owsim_dev_t *sim = plug_sensor(1, 21.5);
    init_hardware();
    announced_rom = sim->rom;
    run_tick(4);
    fake_time_us = 3723 * 1000000ull;
    const char *out = run_command("?");
    char want[64];
    rom_str(want, sizeof(want), sim->rom);
    CHECK_CONTAINS(out, want);
    CHECK_CONTAINS(out, ", conversion busy signal seen, last conversion 75 ms\n");
    CHECK_CONTAINS(out, "# 1-Wire data on GP19, " OLED_NAME " ok\n");
    CHECK_CONTAINS(out, "# last reading (ok): 21.50 C, cold junction 24.00 C, fault bits 0x0, "
                        "DIP address 3, scratchpad 58 01 00 18 F3 FF FF FF");
    CHECK_CONTAINS(out, "# uptime 1:02:03, logging every 5 s, columns: seconds,temp_c\n");
    CHECK_NOT_CONTAINS(out, "sensor status");
    check_comment_lines(out);
}

static void test_console_echo(void) {
    CHECK_STR(type("i 7\r"), "# i 7\n# interval 7 s\n");
    CHECK_INT(log_interval_s, 7);
    // The \n of a \r\n is an empty command
    CHECK_STR(type("i 4\r\n"), "# i 4\n# interval 4 s\n");
    CHECK_STR(type(""), "");
    CHECK_INT(fake_console_pending(), 0);
}

static void test_console_editing(void) {
    CHECK_STR(type("i 8\b9\n"), "# i 8\b \b9\n# interval 9 s\n");
    CHECK_STR(type("i 3\x7f" "2\n"), "# i 3\b \b2\n# interval 2 s\n");
    // Backspace on an empty line does nothing; control characters are dropped
    CHECK_STR(type("\b\x01i\x1b 6\n"), "# i 6\n# interval 6 s\n");
}

static void test_console_line_length(void) {
    // A line holds 31 characters; the rest are dropped, not overflowed
    char input[64];
    snprintf(input, sizeof(input), "i 5%28sxyz\n", "");
    const char *out = type(input);
    char want_echo[40];
    snprintf(want_echo, sizeof(want_echo), "# i 5%28s\n", "");
    CHECK(strncmp(out, want_echo, strlen(want_echo)) == 0);
    CHECK_NOT_CONTAINS(out, "xyz");
    CHECK_CONTAINS(out, "# interval 5 s\n");
}

static void test_console_poll_limits(void) {
    // At most one command per poll
    log_interval_s = 5;
    type("i 2\ni 3\n");
    CHECK_INT(log_interval_s, 2);
    CHECK_INT(fake_console_pending(), 4);
    type("");
    CHECK_INT(log_interval_s, 3);

    // At most 64 characters per poll
    char flood[101];
    memset(flood, 'x', 100);
    flood[100] = '\0';
    type(flood);
    CHECK_INT(fake_console_pending(), 36);
}

static void test_log_line_while_typing(void) {
    owsim_dev_t *sim = plug_sensor(2, 21.5);
    init_hardware();
    announced_rom = sim->rom;
    next_log_s = 5;
    fake_console_input("i 2");
    // The half-typed command is ended, the data line printed, and the command
    // shown again so typing can carry on
    CHECK_STR(run_tick(5), "# i 2\n5,21.50\n# i 2");
    CHECK_STR(type("0\r"), "0\n# interval 20 s\n");
    CHECK_INT(log_interval_s, 20);
}

static void test_interval_change_keeps_due_line(void) {
    owsim_dev_t *sim = plug_sensor(3, 21.5);
    init_hardware();
    announced_rom = sim->rom;
    next_log_s = 5;
    // Typed during the conversion wait of a tick whose line is due
    fake_console_input("i 10\r");
    const char *out = run_tick(5);
    CHECK_STR(out, "# i 10\n# interval 10 s\n5,21.50\n");
    CHECK_INT(next_log_s, 10);
}

static void test_boot_and_log(void) {
    plug_sensor(4, 21.5);
    const char *out;
    // Ticks run at whole seconds from t=3 (after the banner): 13 ticks reach
    // t=15
    CHECK_INT(run_firmware(13, &out), 1);

    const char *banner = "# ht-sensor dev: DFRobot Gravity CT1780 K-type thermocouple logger\n"
                         BUILD_LINE;
    CHECK(strncmp(out, banner, strlen(banner)) == 0);
    CHECK_CONTAINS(out, "# 1-Wire data on GP19, " OLED_NAME " ok\n");
    CHECK_CONTAINS(out, ", conversion busy signal not seen yet\n");
    CHECK_CONTAINS(out, "# uptime 0:00:00, logging every 5 s, columns: seconds,temp_c\n");
    CHECK_NOT_CONTAINS(out, "watchdog");
    CHECK_INT(count(out, "# sensor 3B:"), 1);

    // Data: the header, then a line on each multiple of 5 s
    const char *data = strstr(out, "\nseconds,temp_c\n");
    CHECK(data != NULL);
    if (data != NULL) {
        CHECK_STR(data, "\nseconds,temp_c\n5,21.50\n10,21.50\n15,21.50\n");
    }
    CHECK_INT(fake_watchdog_ms, 5000);
    // On from the start, so a hung bus in setup reboots the board too
    CHECK_INT(fake_watchdog_ms_at_i2c_init, 5000);
    CHECK_INT(fake_i2c_baud, 100000);
    CHECK(fake_gpio_pulled_up[4] && fake_gpio_pulled_up[5]);
    CHECK(fake_gpio_pulled_up[19]);
    CHECK(fake_time_us >= 15 * 1000000ull && fake_time_us < 16 * 1000000ull);
    CHECK(live_screen_shows("21.5^C"));
}

static void test_boot_without_sensor(void) {
    const char *out;
    CHECK_INT(run_firmware(8, &out), 1);
    CHECK_CONTAINS(out, "# sensor not found: check the wiring (see README)\n");
    CHECK_INT(count(out, "# sensor: no CT1780 found on the 1-Wire bus\n"), 1);
    CHECK_CONTAINS(out, "\n5,nan\n10,nan\n");
    CHECK(live_screen_shows("NO PROBE"));
}

static void test_boot_without_oled(void) {
    fake_oled_present = false;
    plug_sensor(5, 30.0);
    const char *out;
    CHECK_INT(run_firmware(3, &out), 1);
    CHECK_CONTAINS(out, "# 1-Wire data on GP19, " OLED_NAME " not responding at I2C address 0x3c\n");
    // Retried every tick, but only reported when that changes
    CHECK_INT(count(out, "OLED not responding"), 1);
    CHECK_INT(fake_oled_frames, 0);
}

static void test_boot_after_watchdog_reset(void) {
    fake_watchdog_caused_reboot = true;
    const char *out;
    CHECK_INT(run_firmware(1, &out), 1);
    CHECK_CONTAINS(out, "# the last restart was the watchdog: the sampling loop had stalled\n");
}

static void test_boot_without_pio(void) {
    fake_pio_full = true;
    const char *out;
    CHECK_INT(run_firmware(1, &out), 2);
    CHECK_STR(fake_panic_msg, "ht-sensor: couldn't set up the 1-Wire bus");
    CHECK_INT(fake_watchdog_ms, 0); // stays stopped, not rebooting
}

static void test_sensor_notices(void) {
    owsim_dev_t *a = plug_sensor(6, 21.5);
    init_hardware();
    announced_rom = a->rom;
    log_interval_s = 1;

    CHECK_STR(run_tick(1), "1,21.50\n");
    CHECK(live_screen_shows("21.5^C"));

    a->present = false;
    CHECK_STR(run_tick(2), "# sensor: no CT1780 found on the 1-Wire bus\n2,nan\n");
    CHECK(live_screen_shows("NO PROBE"));
    CHECK_STR(run_tick(3), "3,nan\n");

    // The same sensor back: no new announcement
    a->present = true;
    CHECK_STR(run_tick(4), "# sensor: ok\n4,21.50\n");

    // A different sensor: a bus error (the old address gets no answer), then
    // the new one is announced
    a->present = false;
    owsim_dev_t *b = plug_sensor(7, -12.5);
    CHECK_STR(run_tick(5), "# sensor: 1-Wire bus error (bad or inconsistent read, missed command, or conversion timeout)\n"
                           "5,nan\n");
    CHECK(live_screen_shows("BUS ERR"));
    char want[128], rom[32];
    rom_str(rom, sizeof(rom), b->rom);
    snprintf(want, sizeof(want), "# sensor %s\n# sensor: ok\n6,-12.50\n", rom);
    CHECK_STR(run_tick(6), want);
    CHECK(live_screen_shows("-12.5^C"));

    owsim_set_reading(b, 2047.75, 24.0, true, CT1780_FAULT_OPEN, 0);
    CHECK_STR(run_tick(7), "# sensor: thermocouple fault (open circuit)\n7,nan\n");
    CHECK(live_screen_shows("TC FAULT"));

    owsim_set_reading(b, 1800.0, 24.0, false, 0, 0);
    CHECK_STR(run_tick(8), "# sensor: reading out of range\n8,nan\n");
    CHECK(live_screen_shows("RANGE"));

    // "?" keeps the last decoded reading, even a bad one, with its status
    const char *out = run_command("?");
    CHECK_CONTAINS(out, "# sensor status: reading out of range\n");
    CHECK_CONTAINS(out, "# last reading (reading out of range): 1800.00 C");
}

static void test_oled_comes_and_goes(void) {
    plug_sensor(8, 50.0);
    fake_oled_present = false;
    init_hardware();
    announced_rom = sensor.rom;
    log_interval_s = 1000;
    next_log_s = 1000;
    CHECK(!oled_ok);

    CHECK_STR(run_tick(1), "");
    fake_oled_present = true; // plugged in late
    CHECK_STR(run_tick(2), "# " OLED_NAME " ok\n");
    CHECK(live_screen_shows("50.0^C"));
    fake_oled_present = false; // unplugged
    CHECK_STR(run_tick(3), "# " OLED_NAME " not responding at I2C address 0x3c\n");
    CHECK_STR(run_tick(4), "");
}

static void test_oled_reinit_interval(void) {
    plug_sensor(9, 50.0);
    init_hardware();
    announced_rom = sensor.rom;
    log_interval_s = 1000;
    next_log_s = 1000;
    next_oled_init_s = 60;
    for (uint32_t t = 1; t <= 130; t++) {
        fake_oled_ncmds = 0;
        run_tick(t);
        // The init sequence starts with 0xAE (display off)
        bool init_sent = fake_oled_ncmds > 0 && fake_oled_cmds[0] == 0xAE;
        CHECK_INT(init_sent, t == 60 || t == 120);
    }
}

#if SSD1306_HEIGHT == 64
// The title condensed at double size in rows 0-1 (the yellow band of a
// two-colour module), the probe status double size in rows 3-4, the version
// and log interval in row 6
static void test_oled_banner(void) {
    hal_i2c_init(OLED_I2C_BAUD);
    oled_ok = oled_try_init();
    oled_banner();
    uint8_t title[2 * 128];
    memcpy(title, fake_oled_frame, sizeof(title));
    CHECK(frame_shows(fake_oled_frame, 3, "NO PROBE", 2));
    CHECK(frame_shows(fake_oled_frame, 6, "VDEV  LOG 5S", 1));
    CHECK(row_blank(fake_oled_frame, 2));
    CHECK(row_blank(fake_oled_frame, 5));
    CHECK(row_blank(fake_oled_frame, 7));

    // The title is "HT SENSOR", centred (125 pixels wide, from x=1)
    ssd1306_clear();
    ssd1306_draw_string_2x_condensed(1, 0, "HT SENSOR");
    CHECK(ssd1306_show());
    CHECK(memcmp(title, fake_oled_frame, sizeof(title)) == 0);
    CHECK(!row_blank(title, 0));

    sensor.found = true;
    log_interval_s = 3600;
    oled_banner();
    CHECK(frame_shows(fake_oled_frame, 3, "PROBE OK", 2));
    CHECK(frame_shows(fake_oled_frame, 6, "VDEV  LOG 3600S", 1));
}
#else
static void test_oled_banner(void) {
    hal_i2c_init(OLED_I2C_BAUD);
    oled_ok = oled_try_init();
    oled_banner();
    CHECK(frame_shows(fake_oled_frame, BANNER_ROW, "HT SENSOR", 1));
    CHECK(frame_shows(fake_oled_frame, BANNER_ROW + 1, "VDEV", 1));
    CHECK(frame_shows(fake_oled_frame, BANNER_ROW + 2, "NO PROBE", 1));
    CHECK(frame_shows(fake_oled_frame, BANNER_ROW + 3, "LOG 5S", 1));
    for (int row = 0; row < SSD1306_HEIGHT / 8; row++) {
        if (row < BANNER_ROW || row > BANNER_ROW + 3) {
            CHECK(row_blank(fake_oled_frame, row));
        }
    }

    sensor.found = true;
    log_interval_s = 3600;
    oled_banner();
    CHECK(frame_shows(fake_oled_frame, BANNER_ROW + 2, "PROBE OK", 1));
    CHECK(frame_shows(fake_oled_frame, BANNER_ROW + 3, "LOG 3600S", 1));
}
#endif

static void test_oled_fits_every_temperature(void) {
    hal_i2c_init(OLED_I2C_BAUD);
    oled_ok = oled_try_init();
    // Every reading the driver accepts must fit across the screen at double
    // size (8 characters); a longer one would draw nothing at all
    for (int q = -270 * 4; q <= 1768 * 4; q++) {
        ct1780_reading_t r = {0};
        r.temp_c = (float)q / 4;
        oled_live(CT1780_OK, &r);
        char want[16];
        snprintf(want, sizeof(want), "%.1f^C", (double)r.temp_c);
        if (strlen(want) > 8 || !live_screen_shows(want)) {
            CHECK(strlen(want) <= 8);
            CHECK(live_screen_shows(want));
            break;
        }
    }
}

int main(void) {
    RUN_TEST(test_next_log_after);
    RUN_TEST(test_format_hms);
    RUN_TEST(test_interval_command);
    RUN_TEST(test_interval_command_rejects_bad_values);
    RUN_TEST(test_unknown_and_empty_commands);
    RUN_TEST(test_help_command);
    RUN_TEST(test_help_shows_last_reading);
    RUN_TEST(test_console_echo);
    RUN_TEST(test_console_editing);
    RUN_TEST(test_console_line_length);
    RUN_TEST(test_console_poll_limits);
    RUN_TEST(test_log_line_while_typing);
    RUN_TEST(test_interval_change_keeps_due_line);
    RUN_TEST(test_boot_and_log);
    RUN_TEST(test_boot_without_sensor);
    RUN_TEST(test_boot_without_oled);
    RUN_TEST(test_boot_after_watchdog_reset);
    RUN_TEST(test_boot_without_pio);
    RUN_TEST(test_sensor_notices);
    RUN_TEST(test_oled_comes_and_goes);
    RUN_TEST(test_oled_reinit_interval);
    RUN_TEST(test_oled_banner);
    RUN_TEST(test_oled_fits_every_temperature);
    free(captured);
    return test_report(SSD1306_HEIGHT == 32 ? "main" : "main (SSD1306_HEIGHT=64)");
}
