# ht-sensor

A high-temperature probe display and serial logger, for 3D-printing jobs like
filament dryers, toaster-oven annealing and desiccant drying. It runs on a
Raspberry Pi Pico 2 or an Adafruit Feather M0 (the WiFi version included),
and is set up so other boards can be added (see [Code layout](#code-layout)).

It reads a DFRobot Gravity CT1780 1-Wire K-type thermocouple amplifier
([SEN0656](https://wiki.dfrobot.com/SEN0656)). The live temperature goes to a
128x32 or 128x64 SSD1306 OLED, and `seconds,temp_c` lines go to the serial
console.

Author: James Morris <jmorris@namei.org>

## Hardware

- A board, either:
  - Raspberry Pi Pico 2 (RP2350). The default build targets its RISC-V cores.
  - Adafruit Feather M0 (SAMD21), e.g. the Feather M0 WiFi (product 3010, or
    3044 with stacking headers). The WiFi module isn't used.
- DFRobot Gravity CT1780 board with its K-type probe. The probe is rated
  0–800 °C. The amplifier board itself is only rated −40–125 °C, so keep it
  outside the oven.
- Optional: an SSD1306 I2C OLED, either a 128x32 one such as the Adafruit
  PiOLED (product 3527, the default build) or a 128x64 one such as the Elegoo
  0.96" I2C OLED (see [128x64 OLED](#128x64-oled)). Without one, the firmware
  runs serial-only. The PiOLED also needs two 4.7 kΩ resistors as I2C
  pull-ups.

### Datasheets

| Part | Chip | Datasheet |
|---|---|---|
| DFRobot Gravity CT1780 board (SEN0656) | Sensylink CT1780 | [Sensylink product page](https://en.sensylink.com/html/web//product/wdcgq/redianouxinhaotiaolixinpian/1788476412286590978.html); [PDF, distributor copy](https://www.weixiaoic.com/uploads/soft/20250603/1-2506031F32G57.pdf). Board: [DFRobot wiki](https://wiki.dfrobot.com/SEN0656) |
| (register layout the CT1780 shares) | Analog Devices MAX31850 | [Product page](https://www.analog.com/en/products/max31850.html) |
| Adafruit PiOLED (128x32) | Solomon Systech SSD1306 | [PDF](https://cdn-shop.adafruit.com/datasheets/SSD1306.pdf) |
| | Univision UG-2832HSWEG02 panel | [PDF](https://cdn-shop.adafruit.com/datasheets/UG-2832HSWEG02.pdf) |
| | Diodes APX803 reset supervisor | [Product page](https://diodes.com/part/view/APX803) |
| Elegoo 0.96" OLED (128x64) | Solomon Systech SSD1306 | [PDF](https://cdn-shop.adafruit.com/datasheets/SSD1306.pdf) |

Sensylink's site refused connections when this was written, so the CT1780
PDF linked here is a distributor's copy of Sensylink's datasheet.

### Wiring: Pico 2

![Wiring diagram: the Pico 2's 3V3(OUT) pin 36 feeds both the CT1780's + and the SSD1306 OLED's VCC. CT1780 − goes to GND pin 38 and D to GP19 (pin 25). The SSD1306 OLED's GND goes to pin 8, SDA to GP4 (pin 6) and SCL to GP5 (pin 7).](docs/wiring.svg)

| Gravity CT1780 | Pico 2 |
|---|---|
| `-` (GND, black wire) | GND, e.g. pin 38 |
| `+` (VCC, red wire) | 3V3(OUT), pin 36. Use 3.3 V, not VBUS: the board's pull-up ties `D` to `+`, so 5 V there would put 5 V on GP19. |
| `D` (1-Wire data, white wire) | GP19, pin 25 |
| thermocouple | red lead → `+RED`, blue lead → `BLUE-` |

The Gravity connector's pins run `-`, `+`, `D`, and the wire colours are those of
the cable that comes with the board.

| SSD1306 OLED (128x32 or 128x64) | Pico 2 |
|---|---|
| SDA | GP4, pin 6 |
| SCL | GP5, pin 7 |
| VCC / GND | 3V3 / GND |

SSD1306 modules put these pins in different orders, so wire by the labels. The
Elegoo 0.96" 128x64 module's header reads `GND VCC SCL SDA`. The Adafruit
PiOLED (128x32) has an unlabelled Raspberry Pi socket underneath: use its pins
1 (3.3V), 3 (SDA), 5 (SCL) and 6 (GND), as in the
[Feather M0 128x32 diagram](docs/wiring-feather-m0-128x32.svg). It has no I2C
pull-ups, so add 4.7 kΩ from SDA and from SCL to 3V3.

**1-Wire pull-up:** the Gravity board has its own, so don't add one. It is R2,
next to the connector: 1 kΩ (marked `01B`) from `D` to `+`. DFRobot doesn't
document it. The firmware also enables the Pico's weak internal pull-up
(~50 kΩ), which does no harm.

If readings fall when the probe is heated, the thermocouple leads are reversed.

### Wiring: Feather M0

With a 128x32 SSD1306 OLED, the Adafruit PiOLED (the default build):

![Wiring diagram: the Feather M0's 3V pin feeds both the CT1780's + and the PiOLED's socket pin 1 (3.3V), and its GND pin goes to the CT1780's − and socket pin 6. CT1780 D goes to pin 5. Socket pin 3 (SDA) goes to the Feather's SDA, and pin 5 (SCL) to SCL. Socket pins 2 and 4 (5V) stay unconnected.](docs/wiring-feather-m0-128x32.svg)

With a 128x64 SSD1306 OLED, the Elegoo 0.96" (build with `OLED_HEIGHT=64`):

![Wiring diagram: the Feather M0's 3V pin feeds both the CT1780's + and the Elegoo OLED's VCC, and its GND pin both grounds. CT1780 D goes to pin 5. The Elegoo's SCL and SDA go to the Feather's SCL and SDA pins.](docs/wiring-feather-m0-128x64.svg)

Built on a breadboard: a Feather M0 WiFi with an Elegoo 0.96" 128x64 OLED,
showing the probe at room temperature.

![A Feather M0 WiFi on a breadboard, wired to an Elegoo 128x64 OLED that shows 21.8°C. Jumper wires run off to the CT1780 board, and the K-type probe lies in front.](docs/feather-m0-build.jpg)

| Gravity CT1780 | Feather M0 |
|---|---|
| `-` (GND, black wire) | GND |
| `+` (VCC, red wire) | 3V. As on the Pico, not USB or BAT: those would put 5 V or the battery voltage on the data pin. |
| `D` (1-Wire data, white wire) | 5 |
| thermocouple | red lead → `+RED`, blue lead → `BLUE-` |

| Feather M0 | 128x32 SSD1306 (Adafruit PiOLED socket) | 128x64 SSD1306 (Elegoo 0.96") |
|---|---|---|
| 3V | pin 1 (3.3V) | VCC |
| GND | pin 6 (GND) | GND |
| SDA (20) | pin 3 (SDA) | SDA |
| SCL (21) | pin 5 (SCL) | SCL |
| (none) | pins 2 and 4 (5V): leave unconnected | |
| 3V | 4.7 kΩ to SDA and 4.7 kΩ to SCL (pull-ups) | not needed |

The PiOLED's socket isn't labelled. With the display side up and the header
above the screen, pin 1 is the socket next to the mounting hole, on the screen
side. That row is pins 1, 3, 5, and the row at the board's edge is 2, 4, 6.

The Feather has no pull-ups on SDA and SCL, and neither has the PiOLED (it
relies on the Raspberry Pi's), so the PiOLED needs the two 4.7 kΩ resistors
(2.2–10 kΩ works). The firmware also turns on the SAMD21's internal pull-ups
(~40 kΩ), but on their own they are too weak: measured on a breadboard, SDA
took about 1.3 µs just to read high, against I2C's 1 µs limit for a full edge,
and the console said `# OLED not responding`. The Elegoo module worked with no
resistors added. The pull-up on the Gravity board's `D` works the same on
either board.

On the Feather M0 WiFi, the ATWINC1500 module uses pins 2, 4, 7, 8 and the SPI
pins, so leave those free. The firmware doesn't touch them, and the module's
enable pin (2) has a pull-down, so the module stays powered off. Pin 9 is
the battery monitor and 13 the red LED, so avoid those too.

## Build and flash: Pico 2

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

To see which build a board is running, type `?` on the serial console. Its
`# build:` line names the git commit the firmware was built from (with
`-dirty` if the tree had uncommitted changes), the board and chip, the OLED
size, and the SDK or Arduino core. On a Pico, `picotool info -a` shows the
commit too, under build attributes.

### 128x64 OLED

The firmware is built for a 128x32 OLED by default. For a 128x64 one, such as
the Elegoo 0.96" I2C OLED, set `OLED_HEIGHT` to 64: change it near the top of
`CMakeLists.txt`, or add `-DOLED_HEIGHT=64` to the first `cmake` command above.
A value given with `-D` stays in the build directory until you give another.
The screens are the same, centred top to bottom. If the text comes out striped
or squashed, the height doesn't match the display. `picotool info` shows which
display a UF2 or a connected Pico's firmware is for, as
`features: 128x64 SSD1306 OLED` or `128x32 SSD1306 OLED`.

The firmware looks for the OLED at I2C address 0x3C, the address most of these
modules use. For one set to 0x3D, see `SSD1306_I2C_ADDR` below.

The build turns off the SDK's "reboot into BOOTSEL when the USB serial port is
opened at 1200 baud" trigger, because a terminal or tool can hit it by accident
and stop monitoring. picotool's own reset (the `-f` above) still works. To turn
that off as well, so that only the BOOTSEL button can put the Pico into the
bootloader, add `PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE=0` to
`target_compile_definitions` in `CMakeLists.txt`.

## Build and flash: Feather M0

The Feather build uses [arduino-cli](https://arduino.github.io/arduino-cli/),
version 1.3 or later (the Arduino IDE 2 includes one, which the Makefile finds
on a Mac):

```sh
make -C ports/arduino                   # 128x32 OLED
make -C ports/arduino OLED_HEIGHT=64    # 128x64 OLED
make -C ports/arduino upload PORT=/dev/cu.usbmodem1101 OLED_HEIGHT=64
```

The profile in `ports/arduino/ht-sensor/sketch.yaml` pins the Adafruit SAMD
core, 1.7.17. The first build downloads it and its toolchain into
arduino-cli's own data directory, separate from the cores the Arduino IDE has
installed. CI also pins the core archive's SHA-256, since Adafruit's board
index, which arduino-cli checks downloads against, isn't signed.

To find the port, run `arduino-cli board list`. `upload` resets the Feather
into its bootloader and flashes it with bossac. If it can't find the board,
double-press the reset button: the red LED pulses while the bootloader waits.
The firmware is written to flash, so it runs on every power-up.

On an Apple silicon Mac, the core's tools (the compiler, ctags and bossac) are
Intel builds, so they need Rosetta 2: `softwareupdate --install-rosetta`. They
run natively on Linux, x86_64 or arm64.

The `# build:` line on a Feather reads, for example:

```
# build: commit 1a2b3c4, feather_m0 samd21g18a, 128x64 SSD1306 OLED, Adafruit SAMD core 1.7.17
```

The 1200 baud reset that `upload` uses stays on, as with any Arduino board: a
terminal that opens the port at 1200 baud resets the Feather into the
bootloader.

## Code layout

- `src/`: everything the boards share. That is the console, logging and
  screens (`app.c`), and the CT1780 and SSD1306 drivers. It also has a
  bit-banged 1-Wire bus for boards without the Pico's PIO
  (`onewire_bitbang.c`). For the Arduino build, this folder and
  `library.properties` form the `ht-sensor` library.
- `src/hal.h`: what each board provides. That is a clock, the console, a
  watchdog, I2C for the OLED, the 1-Wire bus, and a few strings for the
  status.
- `ports/pico/`: the Pico 2 on the Pico SDK, with 1-Wire on PIO
  (`lib/onewire_library/`). Built by `CMakeLists.txt`.
- `ports/arduino/`: an Arduino sketch whose `hal_arduino.cpp` supports SAMD21
  boards, with a profile for the Feather M0.

A new kind of board needs its own implementation of `hal.h`. An Arduino board with a SAMD21 needs only
a profile in `sketch.yaml`, and maybe a different `OW_PIN`. Another Arduino
chip needs its own watchdog and pin code in `hal_arduino.cpp`.

## Tests

The host tests build the shared code and the Pico port for your computer
against a fake Pico SDK, so they run without a board. They need a C compiler
and make:

```sh
make -C test
```

The fake SDK (`test/fake/`, `test/fake_sdk.c`) stands in for the hardware:
a clock that only moves when the firmware sleeps, a console input queue, an
SSD1306 on the I2C bus, and a bit-level 1-Wire bus simulator
(`test/owsim.c`). Its CT1780s can be unplugged, swapped, made to miss a
command or given corrupted reads.

- `test_onewire`: reset, byte transfers and the ROM search on the Pico's PIO
  bus, including the PIO library's local out-of-bounds fix.
- `test_onewire_bitbang`: the same on the bit-banged bus. A fake pin
  (`test/fake_owpin.c`) checks every reset, slot and sample against the
  1-Wire timing limits, and that interrupts are off where they must be.
- `test_ct1780`: decoding across the whole temperature range, faults, the CRC
  and copy checks, a stuck bus, missed conversions and sensor swaps. It is
  built again with `CT1780_CHECK_FAULT=0`, and on the bit-banged bus.
- `test_ssd1306`: the init sequence, frame transfers (whole, or split for a
  bus with a transfer limit such as Arduino's Wire) and text drawing.
- `test_main`: console commands and echo, log timing, status notices, the
  OLED screens, and whole boots on the Pico port.

`test_ssd1306` and `test_main` are built a second time for a 128x64 OLED.
The Feather's own board code (`hal_arduino.cpp`) runs only on the board, so CI
just builds it.

The tests build with UBSan. Where AddressSanitizer works, add it with
`make -C test SANITIZE=-fsanitize=address,undefined`; it hangs at startup with
Apple clang 17. Set `TEST_VERBOSE=1` to see each test's name as it runs.

GitHub Actions (`.github/workflows/ci.yml`) runs the tests on every push and
pull request: with gcc and clang on Linux, with AddressSanitizer added, and
with clang on macOS. It also builds the firmware for both OLED heights with the
same Pico SDK, toolchain and picotool as the VS Code extension, and for the
Feather M0 with arduino-cli and the pinned core. It fails on any compiler
warning in this repository's code, and keeps the firmware files as
downloads on the run's page: `ht-sensor.uf2` and `.elf` for the Pico,
`ht-sensor.ino.bin`, `.hex` and `.elf` for the Feather. Pull request runs
build the firmware but don't keep it, so every download comes from a branch
pushed to this repository.

## Serial output

The console runs on USB (CDC) and on a UART at 115200 8N1: UART0 (GP0 TX /
GP1 RX) on the Pico, Serial1 (pins 1 TX / 0 RX) on the Feather. USB only gets
output while a terminal has the port open. At boot the firmware waits up to
3 s for a USB terminal, so the banner isn't lost.

```
# ht-sensor 0.1.0: DFRobot Gravity CT1780 K-type thermocouple logger
# build: commit 1a2b3c4, pico2 rp2350-riscv, 128x32 SSD1306 OLED, Pico SDK 2.3.1
# 1-Wire data on GP19, 128x32 SSD1306 OLED ok
# sensor 3B:xx:xx:xx:xx:xx:xx:xx, conversion busy signal not seen yet
# uptime 0:00:01, logging every 5 s, columns: seconds,temp_c
# commands: 'i <secs>' sets the log interval (1-3600), '?' shows this status
seconds,temp_c
5,23.25
10,23.50
15,nan
```

On a Feather M0 with the sensor and a 128x64 OLED, here is `?`, then `i 20`. A
log line came due while `i 20` was being typed, so the half-typed command was
shown again below it:

![Serial console on a Feather M0: the ? status (build, 1-Wire on D5, OLED ok, the sensor's ROM code with the busy signal seen, and the last reading of 21.75 C), then the command i 20 interrupted by the log line 1100,21.75, then interval 20 s.](docs/console-feather-m0.png)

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

## SSD1306 OLED

The OLED is set up 0.5 s after power-on: an SSD1306 sent its init sequence
right away misses it on a cold start. If the display doesn't answer, the
firmware retries every second. This also brings back an OLED that was plugged in
late or reconnected. The serial console reports, e.g.,
`# 128x32 SSD1306 OLED ok` or `# 128x32 SSD1306 OLED not responding at I2C
address 0x3c` whenever that changes.

The init sequence is also re-sent every 60 s. An SSD1306 that resets on its
own, e.g. after a brief power dip, still accepts writes but shows nothing, so
this brings it back.

The banner shows until 3 s after boot: the name, version, whether the probe
was found, and the log interval. On a 128x64 display the name is double size
across the top 16 pixel rows, which are yellow on two-colour 0.96" modules,
and the probe status is double size below it. After that the screen shows just the
temperature, at double size, updated once a second. When there's no valid
reading, a status takes its place:

- `NO PROBE`: no CT1780 is answering.
- `BUS ERR`: a bad or inconsistent read, a stuck bus, a missed command, or a
  conversion that never finished.
- `TC FAULT`: the converter flagged a thermocouple fault.
- `RANGE`: the reading is out of range.

## Watchdog

The hardware watchdog is fed after every reading. If the sampling loop stops
for 5 s, the board reboots, so the OLED can't sit on a stale temperature. The
SAMD21's watchdog only has timeouts that are powers of two, so on the Feather
it is the next one down, 4.1 s. The banner after such a reboot includes
`# the last restart was the watchdog: the sampling loop had stalled`.

The watchdog starts first thing at boot, so a hang while setting up, e.g. on
the I2C bus, reboots the board too. A fatal error at boot, such as the 1-Wire
bus failing to set up, turns it off again, so the board stays stopped with
the message on the console rather than rebooting over and over.

I2C transfers have time limits on both boards, so a display bus that's stuck,
e.g. SCL held low by a faulty module or a wiring mistake, just means no
display: the sensor is still read and logged. The Feather's Arduino core waits
without a limit, so its port drives the SAMD21's I2C peripheral itself.

## Build-time options

To change a default on the Pico, add the define to
`target_compile_definitions(ht-sensor ...)` in `CMakeLists.txt`. On the
Feather, pass it to make, e.g.
`make -C ports/arduino EXTRA_DEFINES="-DOW_PIN=6 -DLOG_INTERVAL_S=10"`.

| Define | Default | Meaning |
|---|---|---|
| `LOG_INTERVAL_S` | 5 | Log interval at boot, in seconds. |
| `OW_GPIO` | 19 | Pico: GPIO for the 1-Wire data line. |
| `OW_PIN` | 5 | Feather: Arduino pin for the 1-Wire data line. |
| `BANNER_MS` | 3000 | How long the OLED banner stays up after boot. |
| `OLED_I2C_BAUD` | 100000 | OLED I2C clock. |
| `OLED_POWERUP_MS` | 500 | Time after boot before the OLED is set up. |
| `OLED_REINIT_S` | 60 | How often the OLED init sequence is re-sent. |
| `SSD1306_I2C_ADDR` | 0x3C | OLED I2C address. |
| `WATCHDOG_MS` | 5000 | Watchdog timeout: up to 16777 on the RP2350. The SAMD21 rounds it down to a power-of-two timeout, 1/128 s to 16 s. |
| `CT1780_CHECK_FAULT` | 1 | Treat the scratchpad fault flag as a probe fault. |

## CT1780 notes

The CT1780 is made by Sensylink (see [Datasheets](#datasheets)). The driver
(`src/ct1780.c`) was written before the datasheet turned up, from DFRobot's
Arduino library, [DFRobot_CT1780](https://github.com/DFRobot/DFRobot_CT1780):

- Family code 0x3B.
- Convert T (0x44), then wait 750 ms. This driver asks the sensor when it's
  done instead (see below).
- Read the 9-byte scratchpad (0xBE), protected by CRC8.
- Temperature is 14 bits × 0.25 °C in bytes 0–1.
- The DIP switch address is in byte 4.

That layout matches the MAX31850, so the driver also decodes the MAX31850's
fault flags and cold-junction temperature. The CT1780 datasheet confirms the
same layout: a fault bit in byte 0 bit 0, the cold-junction temperature in
bytes 2–3 (0.0625 °C steps) with open-circuit, short-to-GND and short-to-VDD
bits in byte 2 bits 0–2, and the address pins in byte 4 (upper four bits read
as 1). It also documents the busy signal: after Convert T the chip answers
read slots with 0 until the conversion is done. The fault flags are **not yet
tested on a real CT1780**. To check them, unplug the thermocouple: if the
display shows `TC FAULT`, the fault flag works. If it keeps showing a
temperature instead, build with `CT1780_CHECK_FAULT=0`. `?` prints the raw
scratchpad for looking into this.

The datasheet gives the conversion time as 72 ms typical and 100 ms at most.
Rather than DFRobot's fixed 750 ms, the driver polls the busy signal every
5 ms and reads the result as soon as the sensor says it's done, so a reading
takes about 75 ms. `?` shows how long the last conversion took. A sensor that
never signals busy gets the full 750 ms, and one still signalling busy after
750 ms is reported as a bus error. Each poll asks the sensor before checking
the time, so a poll that comes late, e.g. after a slow USB terminal held up
printing, still gets the finished reading.

On top of the vendor library's checks, the driver:

- Reads the scratchpad twice and rejects the reading unless the two copies
  match. An 8-bit CRC lets about 1 in 256 corrupted reads through; noise is
  very unlikely to corrupt both copies the same way.
- Reads 8 slots straight after Convert T. A MAX31850-style device holds the
  bus low in all of them while converting; a mix of 0s and 1s is noise and
  is ignored. Once a sensor has been seen to signal busy, a Convert T with no
  busy response is a missed command, so the old reading isn't reported as
  new. `?` shows whether the busy signal has been seen. If it is never seen,
  the CT1780 doesn't signal busy, and this check and the polling stay off.
  If a sensor that signalled busy misses 3 Convert Ts in a row, the driver
  stops expecting the signal rather than reporting bus errors for good.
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
  SSD1306 example (BSD-3-Clause, © Raspberry Pi). The changes add a few glyphs,
  double-size text, and frame transfers split to fit the I2C bus.
