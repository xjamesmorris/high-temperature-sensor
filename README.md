# ht-sensor

A Raspberry Pi Pico 2 high-temperature probe display and serial logger, for
3D-printing jobs like filament dryers, toaster-oven annealing and desiccant
drying.

It reads a DFRobot Gravity CT1780 1-Wire K-type thermocouple amplifier
([SEN0656](https://wiki.dfrobot.com/SEN0656)). The live temperature goes to a
128x32 or 128x64 SSD1306 OLED, and `seconds,temp_c` lines go to the serial
console.

Author: James Morris <jmorris@namei.org>

## Hardware

- Raspberry Pi Pico 2 (RP2350). The default build targets its RISC-V cores.
- DFRobot Gravity CT1780 board with its K-type probe. The probe is rated
  0–800 °C. The amplifier board itself is only rated −40–125 °C, so keep it
  outside the oven.
- Optional: an SSD1306 I2C OLED, either 128x32 such as the Adafruit PiOLED
  (the default) or 128x64 such as the Elegoo 0.96" I2C OLED (see
  [128x64 OLED](#128x64-oled)). Without one, the firmware runs serial-only.

### Wiring

![Wiring diagram: the Pico 2's 3V3(OUT) pin 36 feeds both the CT1780's + and the OLED's VCC. CT1780 − goes to GND pin 38 and D to GP19 (pin 25). The OLED's GND goes to pin 8, SDA to GP4 (pin 6) and SCL to GP5 (pin 7).](docs/wiring.svg)

| Gravity CT1780 | Pico 2 |
|---|---|
| `-` (GND, black wire) | GND, e.g. pin 38 |
| `+` (VCC, red wire) | 3V3(OUT), pin 36. Use 3.3 V, not VBUS: the board's pull-up ties `D` to `+`, so 5 V there would put 5 V on GP19. |
| `D` (1-Wire data, white wire) | GP19, pin 25 |
| thermocouple | red lead → `+RED`, blue lead → `BLUE-` |

The Gravity connector's pins run `-`, `+`, `D`, and the wire colours are those of
the cable that comes with the board.

| OLED | Pico 2 |
|---|---|
| SDA | GP4, pin 6 |
| SCL | GP5, pin 7 |
| VCC / GND | 3V3 / GND |

OLED modules put these pins in different orders, so wire by the labels. The
Elegoo 0.96" module's header reads `GND VCC SCL SDA`.

**1-Wire pull-up:** the Gravity board has its own, so don't add one. It is R2,
next to the connector: 1 kΩ (marked `01B`) from `D` to `+`. DFRobot doesn't
document it. The firmware also enables the Pico's weak internal pull-up
(~50 kΩ), which does no harm.

If readings fall when the probe is heated, the thermocouple leads are reversed.

## Build and flash

With the Raspberry Pi Pico VS Code extension, open the folder and use
*Compile Project* / *Run Project*. From a shell, using the extension's tools:

```sh
~/.pico-sdk/cmake/v4.3.4/bin/cmake -S . -B build -G Ninja \
    -DCMAKE_MAKE_PROGRAM=$HOME/.pico-sdk/ninja/v1.13.2/ninja
~/.pico-sdk/ninja/v1.13.2/ninja -C build
```

Flash `build/ht-sensor.uf2` by holding BOOTSEL while plugging in and copying
the file to the RP2350 drive, or run:

```sh
~/.pico-sdk/picotool/2.3.1/picotool/picotool load -fx build/ht-sensor.uf2
```

Either way the firmware is written to flash, so it runs on every power-up.

To see which build a Pico is running, type `?` on the serial console. Its
`# build:` line names the git commit the firmware was built from (with
`-dirty` if the tree had uncommitted changes), the board and platform, the OLED
size and the Pico SDK version. `picotool info -a` shows the commit too, under
build attributes.

### 128x64 OLED

The firmware is built for a 128x32 OLED by default. For a 128x64 one, such as
the Elegoo 0.96" I2C OLED, set `OLED_HEIGHT` to 64: change it near the top of
`CMakeLists.txt`, or add `-DOLED_HEIGHT=64` to the first `cmake` command above.
A value given with `-D` stays in the build directory until you give another.
The screens are the same, centred top to bottom. If the text comes out striped
or squashed, the height doesn't match the display. `picotool info` shows which
display a UF2 or a connected Pico's firmware is for, as `features: 128x64 OLED`
or `128x32 OLED`.

The firmware looks for the OLED at I2C address 0x3C, the address most of these
modules use. For one set to 0x3D, see `SSD1306_I2C_ADDR` below.

The build turns off the SDK's "reboot into BOOTSEL when the USB serial port is
opened at 1200 baud" trigger, because a terminal or tool can hit it by accident
and stop monitoring. picotool's own reset (the `-f` above) still works. To turn
that off as well, so that only the BOOTSEL button can put the Pico into the
bootloader, add `PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE=0` to
`target_compile_definitions` in `CMakeLists.txt`.

## Tests

The host tests build the firmware sources for your computer against a fake
Pico SDK, so they run without a Pico. They need a C compiler and make:

```sh
make -C test
```

The fake SDK (`test/fake/`, `test/fake_sdk.c`) stands in for the hardware:
a clock that only moves when the firmware sleeps, a console input queue, an
SSD1306 on the I2C bus, and a bit-level 1-Wire bus simulator
(`test/owsim.c`). Its CT1780s can be unplugged, swapped, made to miss a
command or given corrupted reads.

- `test_onewire`: the 1-Wire library's reset, byte transfers and ROM search,
  including the local out-of-bounds fix.
- `test_ct1780`: decoding across the whole temperature range, faults, the CRC
  and copy checks, a stuck bus, missed conversions and sensor swaps. It is
  built a second time with `CT1780_CHECK_FAULT=0`.
- `test_ssd1306`: the init sequence, frame transfers and text drawing.
- `test_main`: console commands and echo, log timing, status notices, the
  OLED screens, and whole boots through `main()`.

`test_ssd1306` and `test_main` are built a second time for a 128x64 OLED.

The tests build with UBSan. Where AddressSanitizer works, add it with
`make -C test SANITIZE=-fsanitize=address,undefined`; it hangs at startup with
Apple clang 17. Set `TEST_VERBOSE=1` to see each test's name as it runs.

GitHub Actions (`.github/workflows/ci.yml`) runs the tests on every push and
pull request: with gcc and clang on Linux, with AddressSanitizer added, and
with clang on macOS. It also builds the firmware for both OLED heights with the
same Pico SDK, toolchain and picotool as the VS Code extension, fails on any
compiler warning in this repository's code, and keeps each build's
`ht-sensor.uf2` and `ht-sensor.elf` as a download on the run's page.

## Serial output

The console runs on USB (CDC) and on UART0 (GP0 TX / GP1 RX, 115200 8N1). At
boot the firmware waits up to 3 s for a USB terminal, so the banner isn't lost.

```
# ht-sensor 0.1.0: DFRobot Gravity CT1780 K-type thermocouple logger
# build: commit e01fd7a, pico2 rp2350-riscv, 128x32 OLED, Pico SDK 2.3.1
# 1-Wire data on GP19, OLED ok
# sensor 3B:xx:xx:xx:xx:xx:xx:xx, conversion busy signal not seen yet
# uptime 0:00:01, logging every 5 s, columns: seconds,temp_c
# commands: 'i <secs>' sets the log interval (1-3600), '?' shows this status
seconds,temp_c
5,23.25
10,23.50
15,nan
```

- `seconds` counts whole seconds since power-on. Lines land on multiples of the
  interval.
- `temp_c` is the thermocouple temperature, with 0.25 °C resolution. It reads
  `nan` when there is no valid reading.
- Every other line starts with `#`, so a captured log stays CSV once those
  lines are dropped. Examples: the banner, command replies, `# sensor: ...`
  notices whenever the sensor status changes, and `# sensor 3B:...` whenever
  the readings start coming from a different sensor.

To capture a run:

```sh
screen -L -Logfile run.log /dev/tty.usbmodem* 115200
grep -v '^#' run.log > run.csv
```

### Commands

Type a command and press Enter. What you type is echoed back on a line
starting with `# `, so a captured log stays CSV. If a log line comes due while
you are typing, it is printed on its own line and your unfinished command is
shown again below it.

The console handles at most one command (or 64 characters) between sensor
readings, so a flood of input can't stop the sampling.

| Command | Effect |
|---|---|
| `i <secs>` or `interval <secs>` | Set the log interval, 1–3600 s. It is not saved across a reboot. |
| `i` | Show the current interval. |
| `?` or `help` | Reprint the banner and status, including the build and the last raw scratchpad bytes. |

## OLED

The OLED is set up 0.5 s after power-on: an SSD1306 sent its init sequence
right away misses it on a cold start. If the display doesn't answer, the
firmware retries every second. This also brings back an OLED that was plugged in
late or reconnected. The serial console reports `# OLED ok` or
`# OLED not responding` whenever that changes.

The init sequence is also re-sent every 60 s. An SSD1306 that resets on its
own, e.g. after a brief power dip, still accepts writes but shows nothing, so
this brings it back.

The banner shows until 3 s after boot. After that the screen shows just the
temperature, at double size, updated once a second. When there's no valid
reading, a status takes its place:

- `NO PROBE`: no CT1780 is answering.
- `BUS ERR`: a bad or inconsistent read, a stuck bus, or a missed command.
- `TC FAULT`: the converter flagged a thermocouple fault.
- `RANGE`: the reading is out of range.

## Watchdog

The hardware watchdog is fed after every reading. If the sampling loop stops
for 5 s, the Pico reboots, so the OLED can't sit on a stale temperature. The
banner after such a reboot includes
`# the last restart was the watchdog: the sampling loop had stalled`.

## Build-time options

To change a default, add the define to `target_compile_definitions(ht-sensor ...)`
in `CMakeLists.txt`:

| Define | Default | Meaning |
|---|---|---|
| `LOG_INTERVAL_S` | 5 | Log interval at boot, in seconds. |
| `OW_GPIO` | 19 | GPIO for the 1-Wire data line. |
| `BANNER_MS` | 3000 | How long the OLED banner stays up after boot. |
| `OLED_I2C_BAUD` | 100000 | OLED I2C clock. |
| `OLED_POWERUP_MS` | 500 | Time after boot before the OLED is set up. |
| `OLED_REINIT_S` | 60 | How often the OLED init sequence is re-sent. |
| `SSD1306_I2C_ADDR` | 0x3C | OLED I2C address. |
| `WATCHDOG_MS` | 5000 | Watchdog timeout (up to 16777 on the RP2350). |
| `CT1780_CHECK_FAULT` | 1 | Treat the scratchpad fault flag as a probe fault. |

## CT1780 notes

There is no public datasheet for the CT1780. The driver (`src/ct1780.c`)
follows DFRobot's Arduino library,
[DFRobot_CT1780](https://github.com/DFRobot/DFRobot_CT1780):

- Family code 0x3B.
- Convert T (0x44), then wait 750 ms.
- Read the 9-byte scratchpad (0xBE), protected by CRC8.
- Temperature is 14 bits × 0.25 °C in bytes 0–1.
- The DIP switch address is in byte 4.

That layout matches the MAX31850, so the driver also decodes the MAX31850's
fault flags and cold-junction temperature. Those are **not yet verified on a
real CT1780**. To check them, unplug the thermocouple: if the display shows
`TC FAULT`, the fault flag works. If it keeps showing a temperature instead,
build with `CT1780_CHECK_FAULT=0`. `?` prints the raw scratchpad for looking
into this.

On top of the vendor library's checks, the driver:

- Reads the scratchpad twice and rejects the reading unless the two copies
  match. An 8-bit CRC lets about 1 in 256 corrupted reads through; noise is
  very unlikely to corrupt both copies the same way.
- Reads the bus straight after Convert T. A MAX31850-style device holds it low
  while converting. Once a sensor has been seen to do that, a Convert T with
  no busy response is a missed command, so the old reading isn't reported as
  new. `?` shows whether the busy signal has been seen. If it is never seen,
  the CT1780 doesn't signal busy and this check stays off.
- Searches up to 16 1-Wire devices for a CT1780, so other sensors on the same
  bus don't hide it.

## License

ht-sensor is licensed under the GNU General Public License v3.0 or later. The
full text is in [LICENSE](LICENSE).

## Third-party code

These files keep their own BSD-3-Clause license, which is compatible with the
GPL:

- `lib/onewire_library/`: the PIO 1-Wire driver from
  [pico-examples](https://github.com/raspberrypi/pico-examples) `pio/onewire`
  (BSD-3-Clause, © 2023 mjcross). It has one local fix: a search error no longer
  writes outside the results array.
- `src/ssd1306.*` and `src/ssd1306_font.h`: adapted from the pico-examples
  SSD1306 example (BSD-3-Clause, © Raspberry Pi). The changes add a few glyphs
  and double-size text.
