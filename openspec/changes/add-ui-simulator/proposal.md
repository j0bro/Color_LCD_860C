# Proposal

## Why

Every UI change on the 860C today needs a firmware build, a flash cycle and a real motor (or a bench setup) to see the result, which makes screen, menu and field work slow and hard to debug. The UI code in `firmware/common` and `firmware/860C_850C` already compiles on a host with only about 20 hardware functions missing, so a simulator that runs the real UI code without flashing is within reach and can also be shared as a web page.

## What Changes

- Add a simulator in a new top-level `simulator/` directory that compiles the unchanged 860C UI sources (screens, menus, fields, buttons, state and protocol handling, EEPROM logic, uGUI drawing and fonts) against a simulated hardware layer: 320x480 RGB565 frame buffer, backlight PWM, four active-low buttons, 1 ms time base, 100 ms real-time tick, RTC, two-page flash EEPROM, light sensor, power latch and the USART1 frame interface.
- Add a simulated TSDZ2 motor that talks the real display-motor UART protocol (ALIVE, FIRMWARE_VERSION, CONFIGURATIONS, STATUS, PERIODIC) so the unchanged handshake and frame parser run, with controls for speed, cadence, pedal torque, battery voltage and current, motor temperature, throttle, brake, light sensor, link loss and error injection (E02-E08, undervoltage).
- Add one shared front end (SDL2) built twice from the same code: a native desktop build (debuggable with lldb, optional AddressSanitizer/UBSan) and a WebAssembly build for browsers, with clickable on-screen buttons and keyboard input.
- Add a headless command-line build with a small command language (button presses, waits, motor inputs, PNG screenshots) for scripted checks and CI, plus a smoke test.
- Add a GitHub Actions workflow that builds and tests the simulator and publishes the web build to GitHub Pages from `master`.
- No firmware source file changes. The ARM firmware build output stays byte-identical.

## Capabilities

### New Capabilities
- `ui-simulator`: host simulation of the 860C display UI: which firmware code runs unchanged, the simulated hardware boundary and timing model, input, display output, EEPROM persistence, power-off and reboot, the simulated motor, the command interface, the native, web and headless builds, and the documented fidelity limits.
- `simulator-web-publishing`: continuous integration that builds and tests the simulator and deploys the web build to GitHub Pages.

### Modified Capabilities
None. The display firmware behavior described by `screens-navigation`, `config-menus`, `configurable-fields`, `buttons-hotkeys` and `display-motor-uart-protocol` does not change.

## Impact

- New code only: `simulator/` (C sources, Makefile, web shell page, scripts, README) and `.github/workflows/simulator-pages.yml`.
- Build dependencies for developers: a host C compiler and SDL2 for the native build; Emscripten for the web build. The ARM toolchain and the firmware Makefiles are not touched.
- Repository settings: GitHub Pages must be enabled with source "GitHub Actions" before the deploy job can publish. This change does not change settings.
- The simulator compiles the firmware sources with ARM-like type rules (unsigned `char`, short enums) so data layouts such as the EEPROM image match the ARM build; `long` and pointer sizes match only in the WebAssembly build.
