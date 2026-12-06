// Copyright (C) 2026 James Morris <jmorris@namei.org>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// ht-sensor: high-temperature probe display and serial logger for a
// DFRobot Gravity CT1780 K-type thermocouple board. This is the part every
// board shares; the board itself is behind hal.h.
//
// Shows a startup banner, then just the live temperature on an SSD1306
// 128x32 or 128x64 OLED, and logs "seconds,temp_c" lines to the USB and UART
// serial consoles.
// The sensor is read once a second; log lines go out every LOG_INTERVAL_S
// seconds, changeable at runtime with the "i <secs>" serial command.

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "app.h"
#include "ct1780.h"
#include "hal.h"
#include "ssd1306.h"
#include "version.h"

// Default seconds between log lines; change at runtime with "i <secs>"
#ifndef LOG_INTERVAL_S
#define LOG_INTERVAL_S 5
#endif
#define LOG_INTERVAL_MIN_S 1
#define LOG_INTERVAL_MAX_S 3600
#if LOG_INTERVAL_S < LOG_INTERVAL_MIN_S || LOG_INTERVAL_S > LOG_INTERVAL_MAX_S
#error "LOG_INTERVAL_S must be 1-3600"
#endif

// How long the startup banner stays on the OLED, counted from boot
#ifndef BANNER_MS
#define BANNER_MS 3000
#endif

// I2C clock for the OLED. The firmware turns on the microcontroller's weak
// internal pull-ups, but a display without its own, such as the PiOLED, needs
// 4.7k resistors from SDA and SCL to 3.3V as well (see the README). With
// those it could run at 400 kHz.
#ifndef OLED_I2C_BAUD
#define OLED_I2C_BAUD 100000
#endif

// The SSD1306 misses its init sequence if it's sent right after power-on, so
// the OLED isn't set up until this long after boot
#ifndef OLED_POWERUP_MS
#define OLED_POWERUP_MS 500
#endif

// The OLED is sent its init sequence again this often, in case it reset on
// its own: it would still accept writes but show nothing
#ifndef OLED_REINIT_S
#define OLED_REINIT_S 60
#endif

// The hardware watchdog reboots the board if the sampling loop stops for this
// long, so the OLED can't sit on a stale temperature
#ifndef WATCHDOG_MS
#define WATCHDOG_MS 5000
#endif

// Most console characters handled per poll (and at most one command), so a
// flood of input can't keep the sampling loop from running
#define CONSOLE_MAX_CHARS_PER_POLL 64

static ct1780_t sensor;
static onewire_t *ow_bus;               // NULL if it couldn't be set up
static uint64_t announced_rom;          // sensor ROM last printed on the console
static bool oled_ok;
static uint32_t next_oled_init_s;       // periodic OLED re-init due at this second
static bool watchdog_reset;             // the last reboot was the watchdog firing

static bool sampled;                    // at least one read has been attempted
static ct1780_status_t last_status = CT1780_OK;
static bool have_reading;               // last_reading holds a CRC-valid read
static ct1780_reading_t last_reading;
static uint32_t last_conversion_ms;     // how long the last conversion took
static ct1780_status_t last_reading_status;

static uint32_t log_interval_s = LOG_INTERVAL_S;
static uint32_t next_log_s;             // log on the first tick at or after this
static uint64_t next_tick_ms;           // when the main loop's next tick is due

// The console command being typed. It's echoed on a line starting "# ", so a
// captured log stays CSV.
static char cmd_line[32];
static size_t cmd_len;
static bool echo_open;                  // an echo line is out without its newline

static uint64_t ms_since_boot(void) {
    return hal_time_us() / 1000;
}

static uint32_t seconds_since_boot(void) {
    return (uint32_t)(ms_since_boot() / 1000);
}

// The first multiple of the log interval after second t
static uint32_t next_log_after(uint32_t t) {
    return (t / log_interval_s + 1) * log_interval_s;
}

static void format_hms(char *buf, size_t len, uint32_t t) {
    snprintf(buf, len, "%lu:%02lu:%02lu", (unsigned long)(t / 3600),
             (unsigned long)(t / 60 % 60), (unsigned long)(t % 60));
}

// ---- OLED ----

// Send the display its init sequence. Returns false if it didn't respond.
static bool oled_try_init(void) {
    return ssd1306_init(hal_i2c_write, hal_i2c_max_write());
}

static void oled_center(int row, const char *str) {
    ssd1306_draw_string((SSD1306_WIDTH - 8 * (int)strlen(str)) / 2, row, str);
}

static void oled_center_2x(int row, const char *str) {
    ssd1306_draw_string_2x((SSD1306_WIDTH - 16 * (int)strlen(str)) / 2, row, str);
}

#if SSD1306_HEIGHT == 64
// The title, double size across the top 16 pixel rows (yellow on two-colour
// 0.96" modules), the probe status at double size, then the version and log
// interval
static void oled_banner(void) {
    if (!oled_ok) {
        return;
    }
    const char *title = "HT SENSOR";
    char buf[32];
    ssd1306_clear();
    ssd1306_draw_string_2x_condensed((SSD1306_WIDTH - ssd1306_width_2x_condensed(title)) / 2,
                                     0, title);
    oled_center_2x(3, sensor.found ? "PROBE OK" : "NO PROBE");
    snprintf(buf, sizeof(buf), "V%s  LOG %luS", HT_SENSOR_VERSION, (unsigned long)log_interval_s);
    if (strlen(buf) > SSD1306_WIDTH / 8) {
        snprintf(buf, sizeof(buf), "V%s LOG %luS", HT_SENSOR_VERSION, (unsigned long)log_interval_s);
    }
    oled_center(6, buf);
    oled_ok = ssd1306_show();
}
#else
// Four lines, filling the screen
static void oled_banner(void) {
    if (!oled_ok) {
        return;
    }
    char buf[17];
    ssd1306_clear();
    oled_center(0, "HT SENSOR");
    oled_center(1, "V" HT_SENSOR_VERSION);
    oled_center(2, sensor.found ? "PROBE OK" : "NO PROBE");
    snprintf(buf, sizeof(buf), "LOG %luS", (unsigned long)log_interval_s);
    oled_center(3, buf);
    oled_ok = ssd1306_show();
}
#endif

// Just the temperature, double size in the middle of the screen, or a short
// status in its place when there's no valid reading
static void oled_live(ct1780_status_t status, const ct1780_reading_t *r) {
    if (!oled_ok) {
        return;
    }
    char buf[24];
    switch (status) {
    case CT1780_OK:
        // 1 decimal so that 4-digit temperatures still fit in 8 characters
        snprintf(buf, sizeof(buf), "%.1f^C", (double)r->temp_c);
        break;
    case CT1780_NO_DEVICE:    strcpy(buf, "NO PROBE"); break;
    case CT1780_BUS_ERROR:    strcpy(buf, "BUS ERR"); break;
    case CT1780_PROBE_FAULT:  strcpy(buf, "TC FAULT"); break;
    case CT1780_OUT_OF_RANGE: strcpy(buf, "RANGE"); break;
    }
    ssd1306_clear();
    oled_center_2x((SSD1306_ROWS - 2) / 2, buf);
    oled_ok = ssd1306_show();
}

// ---- serial ----

// Before printing a line nobody typed a command for: end the half-typed
// command's echo line. It stays behind as a "# ..." comment line.
static void echo_break(void) {
    if (echo_open) {
        putchar('\n');
        echo_open = false;
    }
}

// After that output: show the half-typed command again
static void echo_restore(void) {
    if (cmd_len > 0 && !echo_open) {
        printf("# %.*s", (int)cmd_len, cmd_line);
        echo_open = true;
    }
    hal_console_flush();
}

static void print_rom(uint64_t rom) {
    for (int b = 0; b < 8; b++) {
        printf("%02X%s", (unsigned)(uint8_t)(rom >> (8 * b)), b < 7 ? ":" : "");
    }
}

// e.g. "128x32 SSD1306 OLED ok"
static void print_oled_state(void) {
    printf("%dx%d SSD1306 OLED ", SSD1306_WIDTH, SSD1306_HEIGHT);
    if (oled_ok) {
        printf("ok\n");
    } else {
        printf("not responding at I2C address 0x%02x\n", SSD1306_I2C_ADDR);
    }
}

// Everything except data lines starts with '#', so a captured log stays CSV
static void print_status(void) {
    char uptime[16];
    format_hms(uptime, sizeof(uptime), seconds_since_boot());

    printf("# ht-sensor %s: DFRobot Gravity CT1780 K-type thermocouple logger\n",
           HT_SENSOR_VERSION);
    printf("# build: commit %s, %s, %dx%d SSD1306 OLED, %s\n", hal_info.commit, hal_info.board,
           SSD1306_WIDTH, SSD1306_HEIGHT, hal_info.sdk);
    if (watchdog_reset) {
        printf("# the last restart was the watchdog: the sampling loop had stalled\n");
    }
    printf("# 1-Wire data on %s, ", hal_info.ow_pin);
    print_oled_state();
    if (sensor.found) {
        printf("# sensor ");
        print_rom(sensor.rom);
        printf(", conversion busy signal %s", sensor.busy_seen ? "seen" : "not seen yet");
        if (sampled && last_conversion_ms > 0) {
            printf(", last conversion %lu ms", (unsigned long)last_conversion_ms);
        }
        printf("\n");
        announced_rom = sensor.rom;
    } else {
        printf("# sensor not found: check the wiring (see README)\n");
    }
    if (sampled && last_status != CT1780_OK) {
        printf("# sensor status: %s\n", ct1780_status_str(last_status));
    }
    if (have_reading) {
        const ct1780_reading_t *r = &last_reading;
        printf("# last reading (%s): %.2f C, cold junction %.2f C, fault bits 0x%X, DIP address %u, scratchpad",
               ct1780_status_str(last_reading_status), (double)r->temp_c, (double)r->cold_junction_c, r->fault, r->dip_addr);
        for (int i = 0; i < CT1780_SCRATCHPAD_LEN; i++) {
            printf(" %02X", r->scratchpad[i]);
        }
        printf("\n");
    }
    printf("# uptime %s, logging every %lu s, columns: seconds,temp_c\n", uptime,
           (unsigned long)log_interval_s);
    printf("# commands: 'i <secs>' sets the log interval (%d-%d), '?' shows this status\n",
           LOG_INTERVAL_MIN_S, LOG_INTERVAL_MAX_S);
}

static void set_interval_cmd(const char *arg) {
    if (arg == NULL) {
        printf("# interval %lu s\n", (unsigned long)log_interval_s);
        return;
    }
    char *end;
    long n = strtol(arg, &end, 10);
    if (end == arg || *end != '\0' || n < LOG_INTERVAL_MIN_S || n > LOG_INTERVAL_MAX_S) {
        printf("# usage: i <seconds>, %d-%d\n", LOG_INTERVAL_MIN_S, LOG_INTERVAL_MAX_S);
        return;
    }
    log_interval_s = (uint32_t)n;
    next_log_s = next_log_after(seconds_since_boot());
    printf("# interval %lu s\n", (unsigned long)log_interval_s);
}

static void handle_command(char *line) {
    for (char *p = line; *p; p++) {
        *p = (char)tolower((unsigned char)*p);
    }
    char *cmd = strtok(line, " \t");
    if (cmd == NULL) {
        return;
    }
    char *arg = strtok(NULL, " \t");

    if (!strcmp(cmd, "?") || !strcmp(cmd, "h") || !strcmp(cmd, "help")) {
        print_status();
    } else if (!strcmp(cmd, "i") || !strcmp(cmd, "interval")) {
        set_interval_cmd(arg);
    } else if (cmd[0] == 'i' && isdigit((unsigned char)cmd[1])) {
        set_interval_cmd(cmd + 1); // "i10"
    } else {
        printf("# unknown command '%s', '?' for help\n", cmd);
    }
}

// Collect characters from USB/UART without blocking, echo them, and run a
// command at the end of a line. Handles at most one command and
// CONSOLE_MAX_CHARS_PER_POLL characters per call; the rest wait for the next.
static void poll_serial(void) {
    bool any = false;
    for (int n = 0; n < CONSOLE_MAX_CHARS_PER_POLL; n++) {
        int c = hal_console_getchar();
        if (c < 0) {
            break;
        }
        any = true;
        if (c == '\r' || c == '\n') {
            if (echo_open) {
                putchar('\n');
                echo_open = false;
            }
            cmd_line[cmd_len] = '\0';
            cmd_len = 0;
            handle_command(cmd_line);
            break;
        } else if (c == '\b' || c == 0x7f) {
            if (cmd_len > 0) {
                cmd_len--;
                printf("\b \b");
            }
        } else if (isprint(c) && cmd_len < sizeof(cmd_line) - 1) {
            if (!echo_open) {
                printf("# ");
                echo_open = true;
            }
            cmd_line[cmd_len++] = (char)c;
            putchar(c);
        }
    }
    if (any) {
        hal_console_flush();
    }
}

// Keep the console going until when_ms (milliseconds since boot)
static void wait_until_ms(uint64_t when_ms) {
    while (ms_since_boot() < when_ms) {
        poll_serial();
        hal_sleep_ms(5);
    }
}

// ---- main loop ----

// Read the sensor once (about 72 ms, or CT1780_CONVERSION_MS for a sensor
// that doesn't signal busy, with the console still running), log if due,
// update the OLED, feed the watchdog. t is the whole second since boot of
// this tick.
static void tick(uint32_t t) {
    // Decided now: an "i" command typed during the wait below must not drop
    // this tick's line
    bool log_due = t >= next_log_s;

    ct1780_reading_t r;
    ct1780_status_t status = ct1780_start(&sensor);
    if (status == CT1780_OK) {
        uint64_t start_ms = ms_since_boot();
        uint32_t elapsed_ms = 0;
        while (ct1780_busy(&sensor, elapsed_ms)) {
            wait_until_ms(ms_since_boot() + CT1780_POLL_MS);
            elapsed_ms = (uint32_t)(ms_since_boot() - start_ms);
        }
        last_conversion_ms = elapsed_ms;
        status = ct1780_fetch(&sensor, &r);
    } else {
        memset(&r, 0, sizeof(r));
    }

    if (status == CT1780_OK || status == CT1780_PROBE_FAULT || status == CT1780_OUT_OF_RANGE) {
        last_reading = r;
        last_reading_status = status;
        have_reading = true;
    }
    // Say which sensor the readings come from whenever that changes, e.g. a
    // probe swapped, or another CT1780 picked after a bus error
    if (sensor.found && sensor.rom != announced_rom) {
        echo_break();
        printf("# sensor ");
        print_rom(sensor.rom);
        printf("\n");
        announced_rom = sensor.rom;
    }
    if (status != last_status) {
        echo_break();
        if (status == CT1780_PROBE_FAULT) {
            printf("# sensor: %s (%s)\n", ct1780_status_str(status), ct1780_fault_str(r.fault));
        } else {
            printf("# sensor: %s\n", ct1780_status_str(status));
        }
    }
    sampled = true;
    last_status = status;

    if (log_due) {
        echo_break();
        if (status == CT1780_OK) {
            printf("%lu,%.2f\n", (unsigned long)t, (double)r.temp_c);
        } else {
            printf("%lu,nan\n", (unsigned long)t);
        }
        next_log_s = next_log_after(t);
    }

    // Re-send the OLED its init sequence if it isn't answering (it missed it
    // at power-up, or was plugged in late), and every OLED_REINIT_S in case it
    // reset on its own. Report when it comes or goes.
    bool oled_was_ok = oled_ok;
    if (!oled_ok || t >= next_oled_init_s) {
        oled_ok = oled_try_init();
        next_oled_init_s = t + OLED_REINIT_S;
    }
    oled_live(status, &r);
    if (oled_ok != oled_was_ok) {
        echo_break();
        printf("# ");
        print_oled_state();
    }

    echo_restore();
    hal_watchdog_feed();
}

void app_setup(void) {
    watchdog_reset = hal_watchdog_caused_reboot();
    // From here on a stall reboots the board, e.g. a bus that hangs
    hal_watchdog_enable(WATCHDOG_MS);
    hal_i2c_init(OLED_I2C_BAUD);
    ow_bus = hal_onewire_init();
    if (ow_bus != NULL) {
        ct1780_init(&sensor, ow_bus);
    }

    // Give the OLED time to power up, then show the banner before starting
    // the console, which can wait a few seconds for a USB host
    uint64_t now_ms = ms_since_boot();
    if (now_ms < OLED_POWERUP_MS) {
        hal_sleep_ms((uint32_t)(OLED_POWERUP_MS - now_ms));
    }
    oled_ok = oled_try_init();
    oled_banner();

    hal_watchdog_feed();
    hal_console_init();     // up to 3 s, waiting for a USB host
    hal_watchdog_feed();
    if (ow_bus == NULL) {
        hal_panic("ht-sensor: couldn't set up the 1-Wire bus");
    }
    print_status();
    printf("seconds,temp_c\n");

    // Keep the console going until the banner's time is up, feeding the
    // watchdog so a long BANNER_MS can't trip it
    for (uint64_t t = ms_since_boot(); t < BANNER_MS; t = ms_since_boot()) {
        wait_until_ms(t + 100 < BANNER_MS ? t + 100 : BANNER_MS);
        hal_watchdog_feed();
    }
    next_oled_init_s = seconds_since_boot() + OLED_REINIT_S;

    // Sample once a second on whole seconds since boot; log lines land on
    // multiples of the interval (5, 10, 15, ... by default)
    next_log_s = next_log_after(seconds_since_boot());
    next_tick_ms = ms_since_boot();
}

void app_loop(void) {
    wait_until_ms(next_tick_ms);
    uint32_t t = (uint32_t)(ms_since_boot() / 1000);
    next_tick_ms = (uint64_t)(t + 1) * 1000;
    tick(t);
}
