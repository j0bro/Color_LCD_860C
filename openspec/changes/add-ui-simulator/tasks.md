# Tasks

## 1. Build skeleton and hardware layer

- [ ] 1.1 Create `simulator/Makefile` with targets `native`, `headless`, `asan`, `web`, `test`, `clean`, that compiles the firmware UI source set in place with `-DDISPLAY_860C -funsigned-char -fshort-enums` and the defines from `firmware/common/Makefile.common`; verify `make -C simulator headless` links with no undefined symbols
- [ ] 1.2 Implement the core hardware layer (GPIO buttons, backlight PWM, light-sensor ADC, power latch, SysTick, TIM4 start/stop, RTC with backup register, init functions of `main.c`) and the virtual-time scheduler with `longjmp` power-off; verify the headless build boots to the boot screen
- [ ] 1.3 Implement the LCD driver (320x480 RGB565 frame buffer, pixel set, frame fill, straight line, area fill with transparent-to-black) and the dependency-free PNG writer; verify a screenshot of the boot screen opens as a valid PNG
- [ ] 1.4 Implement the two-page flash EEPROM emulation with flash write rules and the persistent blob (file backend, web local storage backend); verify that a setting changed in one headless run is present in the next run with the same `--flash` file
- [ ] 1.5 Verify that `sizeof(eeprom_data_t)` in the simulator equals the ARM build value, and that the ARM `main.bin` is byte-identical to the baseline

## 2. Simulated motor and UART

- [ ] 2.1 Implement the frame-level `usart1_*` functions and UART tracing; verify with `trace on` that the display TX frames match the reference bytes of the `display-motor-uart-protocol` spec (`59 03 04 A0 E0`)
- [ ] 2.2 Implement the motor handshake (ALIVE, FIRMWARE_VERSION, CONFIGURATIONS, STATUS with the 1.0 s delay, communication loss); verify the version reply bytes `43 07 04 01 00 15 34 97 08` and that the display reaches the main screen within 3 s
- [ ] 2.3 Implement PERIODIC telemetry encoding (voltage, currents, speed, wheel ticks, cadence, torque, temperature/throttle, flags, synthetic duty/ERPS/FOC/hall) and fault injection (E02-E08, undervoltage, brake, link, version); verify in headless runs that speed and battery voltage are shown and that an injected error is shown

## 3. Command interface and front ends

- [ ] 3.1 Implement the command language and queue (`help`, `wait`, `press`, `hold`, `release`, motor inputs, `error`, `link`, `motor-version`, `motor-restart`, `light`, `timescale`, `screenshot`, `eeprom-reset`, `status`, `trace`, `quit`) with error reporting; verify a headless script with an unknown command exits non-zero with the line number
- [ ] 3.2 Implement the headless front end (`--flash`, `--fresh`, `--rtc`, `-c`, script files) and the `make -C simulator test` smoke test (boot, buttons, motor input, error injection, power-off and EEPROM persistence across two runs, screenshots); verify the test passes
- [ ] 3.3 Implement the shared SDL2 front end (window surface, integer scaling, backlight dimming, clickable buttons, keyboard mapping, window-title status, stdin commands, re-exec on power-on); verify `make -C simulator native` builds and the program starts and renders
- [ ] 3.4 Build the ASan/UBSan variant and run the smoke test with it; verify the result and record any firmware findings in the README
- [ ] 3.5 Create the web shell page (canvas, HTML controls for motor inputs, faults, time scale, screenshot download, reset to first boot, status) and the Emscripten build with local-storage persistence and reload on power-on; verify in a headless browser that the page boots to the main screen and capture a PNG

## 4. Documentation and publishing

- [ ] 4.1 Write `simulator/README.md` (build and run commands, keys, commands, debugging with lldb, persistence, fidelity limits, sanitizer findings) and add a short pointer in the top-level `README.md`; verify the documented commands run as written
- [ ] 4.2 Add `.github/workflows/simulator-pages.yml` (path-filtered push and pull request triggers, manual run, pinned emsdk, test and web build, Pages upload and deploy on `master` only); verify it with `actionlint` and by running its build commands locally
- [ ] 4.3 Run `openspec validate --all --strict`, the simulator test, the web build and the ARM build comparison as a final integration check

## Workflow follow-up

- Enable GitHub Pages with source "GitHub Actions" in the repository settings (administrator, not part of this change).
- Archive the change after review and merge.
