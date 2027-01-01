# 860C display UI simulator

Runs the real 860C display firmware UI on a computer or in a web browser, without flashing. Use it to develop and check screens, configuration menus, fields, buttons, EEPROM handling and the motor protocol handling.

The simulator compiles the firmware UI sources in place from `../firmware` (no copies, no changes) and replaces only the hardware layer below them: LCD, buttons, timers, RTC, flash EEPROM, power latch, ADC and USART1. A simulated TSDZ2 motor answers with real protocol frames, so the firmware's own handshake, parser, error handling and screens run.

It is **not** an emulator of the STM32 or of the motor firmware. Read [Fidelity limits](#fidelity-limits) before you trust a timing or memory result.

Three programs come from one set of platform sources:

| Program | Use |
|---|---|
| `build/native/sim860c` | Desktop window (SDL2): display, clickable buttons, keyboard, commands on standard input |
| `build/native/sim860c-headless` | Command-line: runs command scripts in virtual time, takes screenshots, checks state; for tests and CI |
| `build/web/index.html` | The desktop front end built with Emscripten, with HTML controls; published on GitHub Pages |

## Requirements

- `clang`, `make`, `python3` (all builds; the firmware units pass through LLVM IR, see [Integer division](#integer-division))
- SDL2 for the desktop window: `brew install sdl2` (macOS) or `apt install libsdl2-dev`
- Emscripten for the web build: `brew install emscripten`, or the [emsdk](https://github.com/emscripten-core/emsdk) version that CI uses (`7.0.5`)

## Build and run

Run the commands from the `simulator` directory (or use `make -C simulator ...` from the repository root).

```sh
make native          # build/native/sim860c
make headless        # build/native/sim860c-headless
make asan            # build/asan/sim860c and build/asan/sim860c-headless (AddressSanitizer + UBSan)
make web             # build/web/index.html, index.js, index.wasm
make test            # headless smoke test, screenshots in build/test/
make test-asan       # the same test with the ASan/UBSan build; lists firmware findings
make layout-check ARM_CC=/path/to/arm-none-eabi-gcc   # sizeof(eeprom_data_t) equal to the ARM build
make clean
```

### Desktop window

```sh
./build/native/sim860c                      # uses ./sim860c-flash.bin for the EEPROM
./build/native/sim860c --fresh --rtc 08:30  # first boot, RTC at 08:30
./build/native/sim860c --scale 3 -c "speed 25; cadence 70"
```

Options: `--flash FILE` (default `sim860c-flash.bin`), `--fresh` (erase the flash image first), `--rtc HH:MM`, `--scale N` (1 to 6, default 2), `-c "commands"`, and script files. You can also type commands on standard input.

| Key | Action |
|---|---|
| Enter or O | ON/OFF button (hold for a long press) |
| Up arrow / Down arrow | UP / DOWN buttons |
| M or Space | M button |
| W / S | speed +1 / -1 km/h |
| D / A | cadence +10 / -10 rpm |
| T / G | pedal torque +20 / -20 ADC steps |
| B | brake on/off |
| E | next error (none, E02 ... E08, undervoltage) |
| K | UART link on/off |
| L | light sensor bright/dark |
| F | time scale 1, 10, 60 |
| P | screenshot `sim860c-NNN.png` |
| Esc | quit |

The keys and the on-screen buttons only change the GPIO pin levels. The firmware's own debounce, click, long-click and combination logic decides the button events. More than one button can be held at the same time (keyboard plus pointer).

The window title shows the status. The shown display brightness follows the backlight PWM value (`0.25 + 0.75 * duty`); screenshots are not dimmed.

### Headless

```sh
./build/native/sim860c-headless --rtc 10:00 -c "wait 3000; screenshot main.png; status"
./build/native/sim860c-headless --flash my.bin tests/scripts/02-ride.sim
```

Options: `--flash FILE` (default: no file, nothing is saved), `--fresh`, `--rtc HH:MM`, `-c "commands"`, script files (`-` reads standard input). Virtual time runs as fast as the host can compute it. The same script with the same `--rtc` time and the same starting flash image gives the same screenshots.

Exit status: 0 when all commands passed, 1 when a command failed while it ran (for example `expect` or `screenshot`; the run stops at the first failure), 2 for a usage or parse error (the simulation does not start).

### Web

```sh
make web
python3 -m http.server -d build/web 8000   # then open http://localhost:8000/
```

Click the display to give it the keyboard focus. The HTML controls set the motor inputs, the fault injection, the light sensor and the time scale, and run commands. "Screenshot" downloads a PNG; "Reset to first boot" erases the stored EEPROM. The URL parameter `c` queues commands at start, for example `index.html?c=hold%20onoff` powers on with ON/OFF held, so the boot screen stays until you release it.

## Commands

All front ends use the same line-based commands: one command per line or separated by `;`, `#` starts a comment. A bad command is reported and changes nothing. `wait` pauses the command queue for virtual time, so scripts are exact.

| Command | Effect |
|---|---|
| `wait <ms>` | pause the queue for virtual time |
| `press <button> [ms]` | hold a button for ms (default 150), then release; buttons: `onoff`, `up`, `down`, `m` |
| `hold <button>` / `release <button>` | hold or release a button |
| `speed <km/h>` | wheel speed (relative values: `+1`, `-1`) |
| `cadence <rpm>` | pedal cadence |
| `torque <adc-steps>` | pedal torque delta (0 to 1023) |
| `voltage <V>` | battery voltage |
| `current <A>` | battery current |
| `motor-current <A>` / `motor-current auto` | motor current (auto: same as battery current) |
| `temperature <C>` (`temp`) | motor temperature, sent when the display asks for temperature control |
| `throttle <0..255>` | throttle value, sent when the display asks for throttle control |
| `brake on\|off\|toggle` | brake signal |
| `error none\|e02\|...\|e08\|undervoltage\|next` | inject a motor error |
| `link on\|off\|toggle` | UART link to the motor |
| `motor-version <a.b.c>` | firmware version the motor reports (set before the handshake) |
| `motor-restart` | power-cycle the simulated motor |
| `light <0..4095>\|dark\|bright\|toggle` | light sensor ADC value |
| `timescale <1..100>\|next` | interactive speed factor (desktop and web) |
| `screenshot <file.png>` | write the frame buffer as a 320x480 PNG |
| `eeprom-reset` | erase the flash image and RTC data; desktop and web reboot as a new display |
| `expect <key> [op] <value>` | check state, op is `=` (default), `!=`, `<`, `<=`, `>`, `>=` |
| `status` | print the status line |
| `trace on\|off` | print every UART frame in hex with time and direction |
| `help`, `quit` | |

`expect` keys: `powered` (0 or 1), `motor` (the firmware motor init state, for example `READY`, `WAIT_MOTOR_ALIVE`, `ERROR_FIRMWARE_VERSION`), `screen` (`boot`, `main1`, `main2`, `main3`, `config`, `off`, `other`) and `ui.<field>`: `wheel_speed_x10`, `battery_voltage_x10`, `battery_current_x5`, `error_states`, `assist_level`, `odometer_x10`, `trip_a_distance_x10`, `motor_temperature`, `pedal_cadence`, `lights`, `riding_mode`, `street_mode`, `wheel_perimeter`.

Firmware behaviour that the scripts show (not simulator choices):

- A new display shows `main2` after the boot screen: the stored screen index starts at 0 and `showNextScreen()` adds 1.
- The boot screen stays while ON/OFF is held, with the motor firmware version from the handshake.
- The configuration menu opens with UP + DOWN + ON/OFF held for 1.5 s; press UP and DOWN first, because an ON/OFF long click that comes first powers the display off (see `tests/scripts/07-config.sim`).
- The main screen shows a wheel speed of 0 for about 5 s after the motor is ready (`ui8_g_motorVariablesStabilized`), and shows the assist mode instead of warnings for about the first 6 s.
- Motor errors blink.

## EEPROM, RTC and power

The two 2 KB flash pages of the EEPROM are emulated with flash rules: erase sets 0xFFFF, and programming a half-word that is not erased fails unless the value is 0. The firmware's own `eeprom.c` and the page algorithm of `eeprom-hw.c` decide what is written.

- Desktop and headless: the image is a file (`--flash`), written through a temporary file. Web: browser local storage, key `sim860c.flash`.
- The file is the 4096-byte flash image and a 32-byte trailer (`860CBKP1`, the RTC backup register, the RTC counter and the host time of the save). While the display is off, the RTC advances with the host clock, as the battery-backed RTC does. `--rtc` sets the time of day at boot.
- The firmware writes the EEPROM when it powers off. If you quit the simulator without a firmware power-off, changes since the last write are lost, as when the battery is disconnected.
- A long ON/OFF press (or the automatic power-off) runs the firmware's `lcd_power_off()`. When it releases the power latch (`system_power(0)`), the simulator stops running firmware code there, instead of the firmware's endless loop, and shows a black display. Press ON/OFF to power on again: the desktop program starts itself again with the same `--flash` and `--scale` options (one-time options such as `--fresh`, `--rtc`, `-c` and scripts are not repeated), and the web page reloads. Headless runs continue with the display off; a new run with the same `--flash` file is the next power-on.

## Debugging

The native builds have debug information. Build without optimization for stepping:

```sh
make clean && make headless native_OPT="-O0 -g"
lldb -- ./build/native/sim860c-headless --rtc 10:00 -c "wait 3000; press up; wait 500"
(lldb) b mainscreen.c:1342
(lldb) run
```

On macOS, `lldb` can start a program only with developer mode on (`sudo DevToolsSecurity -enable`) or after an administrator approves the authorization dialog; without it, `run` stops at "Developer mode is currently disabled".

`trace on` prints every UART frame. `make test-asan` runs the smoke test with AddressSanitizer and UBSan and prints each firmware finding once; the ASan programs continue after a finding when run with `ASAN_OPTIONS=halt_on_error=0`.

## How it works

- **Source set.** From `firmware/common/src`: `buttons.c`, `configscreen.c`, `eeprom.c`, `fonts.c`, `mainscreen.c`, `screen.c`, `state.c`, `ugui.c`, `utils.c` (not `fault.c`). From `firmware/860C_850C/src`: `battery_gui.c`, `mainscreen-850.c`, `lcd.c`, `uart.c`. Build define `DISPLAY_860C`; the version strings come from `firmware/common/Makefile.common`.
- **Replaced hardware layer** (`src/sim_*.c`): the functions that `main.c`, `pins.c`, `adc.c`, `timers.c`, `rtc.c`, `eeprom-hw.c`, `usart1.c` and `ugui_driver/ugui_display_8x0c.c` provide on the display.
- **ARM data model.** Firmware and simulator core compile with `-funsigned-char -fshort-enums`, as ARM GCC does, so `sizeof(eeprom_data_t)` is 600 bytes in both (`make layout-check`). The front ends compile without these flags and use only `include/sim_api.h`.
- **Virtual time.** One loop step is 1 ms: first the motor UART slot, the RTC second and the 100 ms real-time tick (only while the firmware has it enabled), then the main loop body when more than 20 ms have passed (the firmware condition, so it runs every 21 ms). Firmware code takes no virtual time. No threads and no stack switching.
- **UART at frame level.** A display frame goes to the motor model. A motor frame goes to the firmware receive buffer only if its CRC is correct and the previous frame was consumed; otherwise it is dropped, as the display receive code does.
- **Motor model** (`src/sim_motor.c`), after the motor-side protocol baseline of the TSDZ2 firmware: 50 ms communication slots, ALIVE until the first valid display frame, one reply per display frame, firmware version 0.21.52, STATUS 1 after CONFIGURATIONS and 2 from 1.0 s later, communication loss latched after 31 empty slots, PERIODIC telemetry from the inputs (battery voltage as 10-bit ADC value `round(V * 1000 / 86.6)`, currents x5, speed x10, wheel ticks from the wheel perimeter of the last CONFIGURATIONS frame, cadence, torque, temperature or throttle), synthetic duty cycle, ERPS, FOC angle and hall states. Defaults: 52.0 V, 25 °C, link on.

### Integer division

The firmware divides by zero in normal operation, for example in `mainscreen.c` when battery and pedal power are both 0. The Cortex-M3 `UDIV`/`SDIV` instructions return 0 for a zero divisor, so the display continues. On x86 the same code stops with SIGFPE and in WebAssembly it traps.

So the native and web builds compile each firmware unit to LLVM IR, `tools/cm3_div.py` replaces every division whose divisor is not a constant with a call to `src/sim_cm3div.c` (quotient 0 and remainder equal to the dividend for a zero divisor, `INT_MIN / -1 = INT_MIN`), and the IR is then compiled with optimization. The script stops the build if it finds a division it cannot rewrite. The ASan/UBSan build keeps the plain divisions, so UBSan reports them.

## Firmware findings

`make test-asan` reports these in the unchanged firmware (commit of this simulator):

| Location | Finding | When |
|---|---|---|
| `common/src/mainscreen.c:2296` | division by zero | every main-screen update with battery power + pedal power = 0 |
| `common/src/state.c:677`, `678` | division by zero | trip A/B Wh/km with trip distance 0 |
| `common/src/utils.c:49` | division by zero in `map()` | `in_max == in_min` |
| `common/src/state.c:938`, `939` | read of `ui8_battery_soc_used[index]` with index 116 or 249, array size 100 (ASan: global-buffer-overflow) | SOC voltage below the low-voltage cut-off (for example no motor data for 12 s after boot, `link off`) or above the full-charge voltage (`voltage 58.5` with the default 57.4 V) |

The divisions give 0 on the display, so they are harmless there. The out-of-bounds read reads other RAM and can set the SOC reset flag.

A C library difference, found by comparing the builds: `common/src/mainscreen.c:1483` formats the battery range with `"%3u%k%m"`, and `%k` and `%m` are not printf conversions. macOS prints `125km`, the web build (musl) prints `125`. What newlib-nano prints on the display is not checked.

## Tests

`make test` runs `tests/run-tests.sh` with the scripts in `tests/scripts/`: first boot to the main screen, buttons, motor inputs, error injection, long-press power-off, EEPROM persistence in a second run, wrong motor version, no UART link, power-on with ON/OFF held, the configuration menu, a bad command, a failed `expect`, and a repeat run that must give the same screenshot. Screenshots and logs go to `build/test/`.

## Fidelity limits

- Not cycle-accurate. Firmware code takes no virtual time, so the real main-loop period, the time the drawing takes and interrupt preemption are not modeled.
- The STM32F103 RAM, flash and stack limits are not enforced. Code that fits in the simulator can be too large for the display.
- The USART byte stream, DMA and the byte-level receive state machine are not simulated; only complete frames are exchanged.
- The motor is a simple model, not the motor firmware. It does not model the assist algorithms, motor physics or the motor's own timing in detail.
- The native 64-bit programs have 64-bit `long` and pointers; the Cortex-M3 and the WebAssembly build have 32 bits. In the compiled UI code this affects `UG_U32`/`UG_S32` (`unsigned long int`/`signed long int` in `ugui_config.h`) and the `%ld`/`%lu` formats that `screen.c` uses for `int32_t` values. Compare with the web build when a value looks wrong.
- The host C library is used instead of newlib-nano, and host floating point instead of the ARM soft-float library.
- Firmware `assert()` failures stop the simulator.
- Display variants other than the 860C are not built or checked.
