# UI Simulator Specification

## Purpose
Host simulation of the 860C display UI: run the unchanged display firmware UI code on a developer machine or in a browser, without flashing, with simulated display hardware and a simulated TSDZ2 motor, to develop and check screens, menus, fields, buttons and protocol handling.

## ADDED Requirements

### Requirement: Unchanged firmware UI sources
The simulator SHALL compile the 860C UI sources from `firmware/common/src` (all files except `fault.c`) and `battery_gui.c`, `mainscreen-850.c`, `lcd.c` and `uart.c` from `firmware/860C_850C/src` in place, without copying or modifying them, and SHALL replace only the hardware layer below them. Adding or building the simulator SHALL NOT change any file under `firmware/` or the ARM build output.

#### Scenario: Source set
- **WHEN** the simulator is built
- **THEN** it compiles `buttons.c`, `configscreen.c`, `eeprom.c`, `fonts.c`, `mainscreen.c`, `screen.c`, `state.c`, `ugui.c` and `utils.c` from `firmware/common/src` and `battery_gui.c`, `mainscreen-850.c`, `lcd.c` and `uart.c` from `firmware/860C_850C/src`
- **AND** it uses the build define `DISPLAY_860C` by default and the version strings from `firmware/common/Makefile.common`

#### Scenario: Replaced hardware layer
- **WHEN** the simulator links
- **THEN** the simulator itself provides the functions that `main.c`, `pins.c`, `adc.c`, `timers.c`, `rtc.c`, `eeprom-hw.c`, `usart1.c` and `ugui_driver/ugui_display_8x0c.c` provide on hardware, and none of those files is compiled

#### Scenario: ARM build unaffected
- **WHEN** the 860C firmware is built with `make DISPLAY_VERSION=860C_BOOTLOADER` in `firmware/860C_850C/src` before and after the simulator is added
- **THEN** `main.bin` is byte-identical

### Requirement: ARM-compatible data model
The simulator SHALL compile the firmware sources with unsigned plain `char` and with enums sized to their smallest integer type, as the ARM GCC build does, so structure layouts and the EEPROM image match the display. Differences in `long` and pointer size SHALL be documented.

#### Scenario: EEPROM structure size
- **WHEN** `sizeof(eeprom_data_t)` is evaluated in the simulator and in the ARM build (`make -C simulator layout-check` with an ARM GCC that has newlib headers)
- **THEN** both values are equal

#### Scenario: Integer model per build
- **WHEN** the WebAssembly build runs
- **THEN** `long` and pointers are 32 bits as on the Cortex-M3
- **AND** the native 64-bit build has 64-bit `long` and pointers, which the README lists as a fidelity limit

### Requirement: Boot sequence
The simulator SHALL power on the simulated display with the initialization order of `firmware/860C_850C/src/main.c`: pins, ADC, power latch on, 1 ms time base, USART1, EEPROM, RTC, backlight timer, LCD, 100 ms timer, screen init, then the boot screen.

#### Scenario: First screen
- **WHEN** the simulator starts with the simulated motor connected
- **THEN** the boot screen is drawn first, with the display firmware version string
- **AND** the firmware leaves the boot screen by its own logic after the motor handshake, without simulator-specific screen code

### Requirement: Virtual time and scheduling
The simulator SHALL run the firmware on a virtual 1 ms clock: the main loop body runs when more than 20 ms have passed since its last run, the 100 ms real-time tick runs only while the firmware has it enabled, and the RTC second tick runs every 1000 ms. Firmware code SHALL take zero virtual time.

#### Scenario: Cooperative schedule
- **WHEN** virtual time advances by 1 ms
- **THEN** the simulator first runs the timer events that are due (motor UART slot, RTC second, 100 ms tick) and then the main loop body if it is due
- **AND** interrupt-like code never preempts the main loop, so no threads or stack switching are needed

#### Scenario: 100 ms tick stopped
- **WHEN** the firmware stops the real-time tick (TIM4 disabled)
- **THEN** the tick counter does not advance until the firmware starts it again, as the stopped hardware timer does

#### Scenario: Interactive speed
- **WHEN** a native or web front end runs
- **THEN** virtual time follows real time multiplied by a time scale (default 1, selectable from 1 to 100)
- **AND** one frame advances at most 250 ms of real time, so a debugger pause does not cause a large time jump

#### Scenario: Headless determinism
- **WHEN** the headless build runs a script
- **THEN** virtual time advances as fast as the host can compute
- **AND** the same script with the same `--rtc` time and the same starting flash image gives the same screenshots on every run

### Requirement: Display output
The simulator SHALL provide a 320x480 RGB565 frame buffer with the uGUI driver functions of the 860C LCD driver (pixel set, frame fill, straight line, area fill) and SHALL show it scaled with nearest-neighbour pixels. Shown brightness SHALL follow the backlight PWM compare value.

#### Scenario: Transparent color
- **WHEN** the firmware draws a pixel, frame or line with the uGUI transparent color `C_TRANSPARENT`
- **THEN** the frame buffer is not changed
- **AND** an area fill writes black for transparent pixels, as the hardware driver does

#### Scenario: Backlight
- **WHEN** the firmware sets the backlight compare value `v` (0 to 40000)
- **THEN** the shown image is dimmed to `0.25 + 0.75 * v / 40000` of full brightness
- **AND** the frame buffer and screenshots are not dimmed

#### Scenario: Powered off
- **WHEN** the simulated display is powered off
- **THEN** the shown display area is black

### Requirement: Button input
The simulator SHALL emulate ON/OFF, UP, DOWN and M as active-low GPIO inputs on the pins of the selected build variant and SHALL change only pin levels, so the firmware debounce, click, long-click and combination logic decides all button events.

#### Scenario: Keyboard and pointer
- **WHEN** the user holds Enter or O, the Up arrow, the Down arrow, or M or Space, or holds the pointer on the matching on-screen button
- **THEN** the ON/OFF, UP, DOWN or M pin reads 0 while the key or pointer is held and reads 1 after release
- **AND** more than one button can be held at the same time

#### Scenario: Long press decided by the firmware
- **WHEN** the ON/OFF pin is held low on the main screen for the firmware long-click threshold (75 main-loop runs, about 1.6 s of virtual time)
- **THEN** the firmware itself detects the long click and powers off (see "Power-off and reboot")

### Requirement: Flash EEPROM emulation
The simulator SHALL emulate the two 2 KB flash pages used for the EEPROM with flash rules (erase sets all half-words to 0xFFFF; programming a half-word that is not erased fails unless the value is 0) and SHALL keep the image in persistent storage between runs.

#### Scenario: First boot
- **WHEN** the persistent storage is empty or erased
- **THEN** the flash image is all 0xFFFF and the firmware starts with its default configuration as a new display does, and stores it at its next EEPROM write

#### Scenario: Persistence
- **WHEN** the firmware writes the EEPROM (for example at power-off)
- **THEN** the native and headless builds save the flash image to a file (`--flash <file>`; default `sim860c-flash.bin` in the working directory for the native build, no file for headless unless given) and the web build saves it in browser local storage
- **AND** the next start reads it back, so changed settings and odometer values survive a restart

#### Scenario: Reset to first boot
- **WHEN** the user runs `eeprom-reset` or presses the web "Reset to first boot" button
- **THEN** the stored flash image and RTC backup data are erased
- **AND** the native and web builds reboot as a new display

### Requirement: RTC and backup domain
The simulator SHALL emulate the RTC seconds counter and the backup register that marks it configured. On first boot the firmware sets 00:00; after that the counter SHALL keep running while the simulated display is off, using host wall-clock time, and SHALL be stored with the flash image.

#### Scenario: Fixed start time
- **WHEN** the simulator starts with `--rtc HH:MM`
- **THEN** the RTC counter at boot is that time of day and it advances with virtual time

### Requirement: Power-off and reboot
When the firmware cuts its power latch, the simulator SHALL stop running firmware code at that point instead of executing the firmware's endless loop, SHALL show a black display, and SHALL reboot with fresh RAM state and the stored flash image when ON/OFF is pressed.

#### Scenario: Power-off saves EEPROM
- **WHEN** the firmware powers off (long ON/OFF click or automatic power-off timeout)
- **THEN** the EEPROM write that the firmware does before the power cut is saved, and no more firmware code runs

#### Scenario: Power on again
- **WHEN** ON/OFF is pressed while powered off in the native or web build
- **THEN** the simulator restarts the program (native: the process re-executes itself with the same `--flash` and `--scale` options, without the one-time options `--fresh`, `--rtc`, `-c` and script files; web: the page reloads without its `c` start commands), so all firmware variables start from their initial values

#### Scenario: Headless power-off
- **WHEN** the firmware powers off during a headless script
- **THEN** later commands still run, screenshots show the black display, and a new headless run with the same `--flash` file acts as the next power-on

### Requirement: UART frame interface
The simulator SHALL connect the firmware UART layer to the simulated motor at frame level: every frame the firmware sends goes to the motor, and a motor frame is handed to the firmware only if its CRC is correct and the previous frame was consumed. The byte-level USART interrupt and DMA are not simulated.

#### Scenario: Frame hand-over
- **WHEN** the motor sends a frame while an earlier frame is still waiting to be parsed
- **THEN** the new frame is dropped, as the display receive code does

#### Scenario: Trace
- **WHEN** UART tracing is on (`trace on`)
- **THEN** every frame in both directions is printed in hex with the virtual time and the direction

### Requirement: Simulated motor handshake
The simulated motor SHALL answer with the frame bytes of the motor-side protocol: ALIVE every 50 ms until the first valid display frame, then one reply per display frame in the next 50 ms slot, firmware version 0.21.52 by default, STATUS 1 after CONFIGURATIONS, STATUS 2 from 1.0 s later, and STATUS 0 after a PERIODIC frame.

#### Scenario: Normal start
- **WHEN** the display boots with the simulated motor connected
- **THEN** the firmware reaches its READY state and shows the main screen within 3 s of virtual time

#### Scenario: Version reply bytes
- **WHEN** the motor answers a FIRMWARE_VERSION request before its first configuration delay is complete
- **THEN** it sends `43 07 04 01 00 15 34 97 08` (system state bit 0 set, version 0.21.52)

### Requirement: Simulated motor telemetry
The simulated motor SHALL encode its inputs in each PERIODIC reply (29-byte frame, `LEN` 27) with the offsets and scaling of the `display-motor-uart-protocol` capability, so the display shows the input values after its own filtering.

#### Scenario: Input encoding
- **WHEN** the inputs are set
- **THEN** battery voltage V is sent as the 10-bit ADC value `round(V * 1000 / 86.6)`, battery and motor current A as `round(A * 5)`, wheel speed as km/h x10, cadence in rpm and the pedal torque delta in ADC steps
- **AND** offset 10 carries the motor temperature in degrees C when the display requests temperature control and the throttle value when it requests throttle control (PERIODIC request offset 10)

#### Scenario: Distance
- **WHEN** the wheel speed is not zero
- **THEN** the wheel tick counter (offsets 21-23) advances by the travelled distance divided by the wheel perimeter from the last CONFIGURATIONS frame, so the display odometer and trip distance advance

### Requirement: Fault injection
The simulator SHALL let the user inject the motor error bits E02 to E08, the undervoltage shutdown, the brake signal, a wrong motor firmware version and loss of the UART link, so the display error and warning paths can be tested.

#### Scenario: Error bits
- **WHEN** the user selects error E02, E03, E04, E05, E06, E07 or E08
- **THEN** the motor system-state byte (PERIODIC offset 19, FIRMWARE_VERSION offset 3) has bit 1, 2, 3, 4, 5, 6 or 7 set until the error is cleared or the motor restarts

#### Scenario: Undervoltage
- **WHEN** the user selects the undervoltage error
- **THEN** the system state has bit 5 set and PERIODIC offset 8 bit 6 is set, which the display shows as error 9

#### Scenario: Link loss at boot
- **WHEN** the link is off when the display boots
- **THEN** the motor sends nothing, and the display stays on the boot screen with its "Wait TSDZ2" message and, after its 50 s timeout, "Error brakes or comms"

#### Scenario: Wrong version
- **WHEN** the motor version is set to `0.20.1` before the display boots
- **THEN** the display shows its "TSDZ2 firmware error" boot message

### Requirement: Command interface
The simulator SHALL accept one line-based command language in all front ends: headless scripts, native standard input, the web page controls and the web page URL parameter `c` (commands queued at start). A `wait` command SHALL pause the command queue for virtual time. Unknown commands and bad arguments SHALL be reported and SHALL NOT change the state.

#### Scenario: Command set
- **WHEN** `help` runs
- **THEN** the simulator lists at least `wait`, `press`, `hold`, `release`, `speed`, `cadence`, `torque`, `voltage`, `current`, `motor-current`, `temperature`, `throttle`, `brake`, `error`, `link`, `motor-version`, `motor-restart`, `light`, `timescale`, `screenshot`, `eeprom-reset`, `status`, `trace` and `quit`

#### Scenario: Timed button press
- **WHEN** the queue holds `press up 200` followed by `screenshot a.png`
- **THEN** the UP pin is low for 200 ms of virtual time and the screenshot is taken after the release

#### Scenario: Bad command in a headless script
- **WHEN** a headless script contains an unknown command
- **THEN** the simulator prints the line number and the error and exits with a non-zero status

### Requirement: Cortex-M3 integer division
The native and web builds SHALL give firmware integer division the Cortex-M3 result on every host: a zero divisor gives quotient 0 and a remainder equal to the dividend, and `INT_MIN / -1` gives `INT_MIN`, so firmware code that divides by zero continues as on the display instead of stopping with SIGFPE (x86) or a WebAssembly trap. The build SHALL fail if a firmware division cannot be converted. The sanitizer build SHALL keep the plain division so UBSan reports it.

#### Scenario: Idle main screen on x86 and in the browser
- **WHEN** the display shows the main screen with zero battery and pedal power, which divides by zero in `mainscreen.c`
- **THEN** the simulator continues on an x86_64 host and in the browser, and the firmware gets the value 0

#### Scenario: Sanitizer build
- **WHEN** `make -C simulator test-asan` runs
- **THEN** the smoke test runs with AddressSanitizer and UBSan, continues after a finding, and prints each firmware finding once

### Requirement: Screenshots
The simulator SHALL write the frame buffer as a 320x480 8-bit RGB PNG file on request, converting RGB565 by bit replication, without backlight dimming.

#### Scenario: Screenshot command
- **WHEN** `screenshot out.png` runs in the native or headless build
- **THEN** `out.png` is a valid PNG of the current display content

#### Scenario: Web screenshot
- **WHEN** the web user presses the screenshot button
- **THEN** the browser downloads the same 320x480 PNG

### Requirement: Native, web and headless builds
The simulator SHALL build from one set of platform sources into a native desktop program, a WebAssembly page and a headless command-line program; the native and web builds SHALL share one SDL2 front end. The native build SHALL have an AddressSanitizer/UBSan variant.

#### Scenario: Build commands
- **WHEN** `make -C simulator native`, `headless`, `asan` or `web` runs with the required tools installed (clang, make and python3; SDL2 for the desktop programs; Emscripten for the web page)
- **THEN** it produces `simulator/build/native/sim860c`, `simulator/build/native/sim860c-headless`, `simulator/build/asan/sim860c-headless` and `simulator/build/asan/sim860c`, or `simulator/build/web/index.html` with its `.js` and `.wasm` files

#### Scenario: Smoke test
- **WHEN** `make -C simulator test` runs
- **THEN** the headless program boots to the main screen, exercises buttons, a motor input, an injected error and a power-off with EEPROM persistence, and writes screenshots
- **AND** the test fails if a script command fails or an expected firmware state is not reached

#### Scenario: Web page
- **WHEN** `build/web/index.html` is served over HTTP and opened in a current browser
- **THEN** the display boots in the page, the on-screen and keyboard buttons work, and HTML controls set the motor inputs, fault injection and time scale and run the reset through the command interface

### Requirement: Documented fidelity limits
The simulator SHALL document what it does not model: it is not cycle-accurate, firmware code takes no virtual time, the real main-loop period and interrupt preemption differ, STM32F103 RAM, flash and stack limits are not enforced, the USART byte stream and DMA are not simulated, and the motor is a simple model, not the motor firmware.

#### Scenario: README
- **WHEN** a developer reads `simulator/README.md`
- **THEN** it lists these limits, the build and run commands, the key and command reference, and how to debug the native build
