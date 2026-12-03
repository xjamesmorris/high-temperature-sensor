// ht-sensor: high-temperature probe display and serial logger for a
// DFRobot Gravity CT1780 K-type thermocouple board on a Raspberry Pi Pico 2.
//
// Shows a startup banner, then the live temperature on an SSD1306 128x32
// OLED, and logs "seconds,temp_c" lines to the USB and UART serial consoles.
// The sensor is read once a second; log lines go out every LOG_INTERVAL_S
// seconds, changeable at runtime with the "i <secs>" serial command.

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/binary_info.h"
#include "hardware/i2c.h"
#include "ct1780.h"
#include "ssd1306.h"

#ifndef HT_SENSOR_VERSION
#define HT_SENSOR_VERSION "dev"
#endif

// Default seconds between log lines; change at runtime with "i <secs>"
#ifndef LOG_INTERVAL_S
#define LOG_INTERVAL_S 5
#endif
#define LOG_INTERVAL_MIN_S 1
#define LOG_INTERVAL_MAX_S 3600

// GPIO for the CT1780 1-Wire data line (the Gravity board's "D" pin):
// GP19 is physical pin 25
#ifndef OW_GPIO
#define OW_GPIO 19
#endif

// How long the startup banner stays on the OLED, counted from boot
#ifndef BANNER_MS
#define BANNER_MS 3000
#endif

// I2C clock for the OLED. The PiOLED has no pull-up resistors on SDA/SCL (a
// Raspberry Pi provides them), so this relies on the Pico's weak internal
// pull-ups and runs at 100 kHz. With external 4.7k pull-ups to 3.3V it can be
// raised to 400 kHz.
#ifndef OLED_I2C_BAUD
#define OLED_I2C_BAUD 100000
#endif

bi_decl(bi_1pin_with_name(OW_GPIO, "CT1780 1-Wire data"));
#if defined(PICO_DEFAULT_I2C_SDA_PIN) && defined(PICO_DEFAULT_I2C_SCL_PIN)
bi_decl(bi_2pins_with_func(PICO_DEFAULT_I2C_SDA_PIN, PICO_DEFAULT_I2C_SCL_PIN, GPIO_FUNC_I2C));
#endif

static ct1780_t sensor;
static bool oled_ok;

static bool sampled;                    // at least one read has been attempted
static ct1780_status_t last_status = CT1780_OK;
static bool have_reading;               // last_reading holds a CRC-valid read
static ct1780_reading_t last_reading;

static uint32_t log_interval_s = LOG_INTERVAL_S;
static uint32_t next_log_s;             // log on the first tick at or after this

static uint64_t ms_since_boot(void) {
    return time_us_64() / 1000;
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

// Set up the OLED on the default I2C pins (GP4 = SDA, GP5 = SCL on Pico 2).
// Returns false if the display didn't respond.
static bool oled_init(void) {
#if defined(i2c_default) && defined(PICO_DEFAULT_I2C_SDA_PIN) && defined(PICO_DEFAULT_I2C_SCL_PIN)
    i2c_init(i2c_default, OLED_I2C_BAUD);
    gpio_set_function(PICO_DEFAULT_I2C_SDA_PIN, GPIO_FUNC_I2C);
    gpio_set_function(PICO_DEFAULT_I2C_SCL_PIN, GPIO_FUNC_I2C);
    gpio_pull_up(PICO_DEFAULT_I2C_SDA_PIN);
    gpio_pull_up(PICO_DEFAULT_I2C_SCL_PIN);
    return ssd1306_init(i2c_default);
#else
    return false;
#endif
}

static void oled_center(int row, const char *str) {
    ssd1306_draw_string((SSD1306_WIDTH - 8 * (int)strlen(str)) / 2, row, str);
}

static void oled_center_2x(int row, const char *str) {
    ssd1306_draw_string_2x((SSD1306_WIDTH - 16 * (int)strlen(str)) / 2, row, str);
}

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
    ssd1306_show();
}

// Big temperature (or error) on rows 0-1, uptime and log interval on row 3
static void oled_live(ct1780_status_t status, const ct1780_reading_t *r, uint32_t t) {
    if (!oled_ok) {
        return;
    }
    char buf[24];
    ssd1306_clear();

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
    oled_center_2x(0, buf);

    char uptime[16];
    format_hms(uptime, sizeof(uptime), t);
    ssd1306_draw_string(0, 3, uptime);
    snprintf(buf, sizeof(buf), "LOG %luS", (unsigned long)log_interval_s);
    if (strlen(uptime) + 1 + strlen(buf) > SSD1306_WIDTH / 8) {
        snprintf(buf, sizeof(buf), "%luS", (unsigned long)log_interval_s);
    }
    ssd1306_draw_string(SSD1306_WIDTH - 8 * (int)strlen(buf), 3, buf);

    ssd1306_show();
}

// ---- serial ----

static void print_rom(uint64_t rom) {
    for (int b = 0; b < 8; b++) {
        printf("%02X%s", (unsigned)(uint8_t)(rom >> (8 * b)), b < 7 ? ":" : "");
    }
}

// Everything except data lines starts with '#', so a captured log stays CSV
static void print_status(void) {
    char uptime[16];
    format_hms(uptime, sizeof(uptime), seconds_since_boot());

    printf("# ht-sensor %s: DFRobot Gravity CT1780 K-type thermocouple logger\n",
           HT_SENSOR_VERSION);
    printf("# 1-Wire data on GP%d, OLED %s\n", OW_GPIO,
           oled_ok ? "ok" : "not responding at I2C address 0x3c");
    if (sensor.found) {
        printf("# sensor ");
        print_rom(sensor.rom);
        printf("\n");
    } else {
        printf("# sensor not found: check the wiring and the pull-up on D (see README)\n");
    }
    if (sampled && last_status != CT1780_OK) {
        printf("# sensor status: %s\n", ct1780_status_str(last_status));
    }
    if (have_reading) {
        const ct1780_reading_t *r = &last_reading;
        printf("# last reading %.2f C, cold junction %.2f C, fault bits 0x%X, DIP address %u, scratchpad",
               (double)r->temp_c, (double)r->cold_junction_c, r->fault, r->dip_addr);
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

// Collect characters from USB/UART without blocking; run a command per line
static void poll_serial(void) {
    static char line[32];
    static size_t len;
    int c;
    while ((c = getchar_timeout_us(0)) != PICO_ERROR_TIMEOUT) {
        if (c == '\r' || c == '\n') {
            line[len] = '\0';
            len = 0;
            handle_command(line);
        } else if (c == '\b' || c == 0x7f) {
            if (len > 0) {
                len--;
            }
        } else if (isprint(c) && len < sizeof(line) - 1) {
            line[len++] = (char)c;
        }
    }
}

// ---- main loop ----

// Read the sensor once (blocks ~750 ms), log if due, update the OLED.
// t is the whole second since boot that this tick belongs to.
static void tick(uint32_t t) {
    ct1780_reading_t r;
    ct1780_status_t status = ct1780_read(&sensor, &r);

    if (status == CT1780_OK || status == CT1780_PROBE_FAULT || status == CT1780_OUT_OF_RANGE) {
        last_reading = r;
        have_reading = true;
    }
    if (status != last_status) {
        if (status == CT1780_PROBE_FAULT) {
            printf("# sensor: %s (%s)\n", ct1780_status_str(status), ct1780_fault_str(r.fault));
        } else {
            printf("# sensor: %s\n", ct1780_status_str(status));
        }
    }
    sampled = true;
    last_status = status;

    if (t >= next_log_s) {
        if (status == CT1780_OK) {
            printf("%lu,%.2f\n", (unsigned long)t, (double)r.temp_c);
        } else {
            printf("%lu,nan\n", (unsigned long)t);
        }
        next_log_s = next_log_after(t);
    }

    oled_live(status, &r, t);
}

int main(void) {
    // Banner on the OLED first: stdio_init_all() can wait up to 3 s for USB
    oled_ok = oled_init();
    bool ow_ok = ct1780_init(&sensor, pio0, OW_GPIO);
    oled_banner();

    stdio_init_all();
    if (!ow_ok) {
        panic("ht-sensor: couldn't claim a PIO state machine for the 1-Wire bus");
    }
    print_status();
    printf("seconds,temp_c\n");

    while (ms_since_boot() < BANNER_MS) {
        poll_serial();
        sleep_ms(10);
    }

    // Sample once a second on whole seconds since boot; log lines land on
    // multiples of the interval (5, 10, 15, ... by default)
    next_log_s = next_log_after(seconds_since_boot());
    uint64_t next_tick_ms = 0;
    while (true) {
        poll_serial();
        uint64_t now_ms = ms_since_boot();
        if (now_ms < next_tick_ms) {
            sleep_ms(10);
            continue;
        }
        uint32_t t = (uint32_t)(now_ms / 1000);
        next_tick_ms = (uint64_t)(t + 1) * 1000;
        tick(t);
    }
}
