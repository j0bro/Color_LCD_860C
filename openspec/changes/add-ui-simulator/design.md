# Design

## Context

See proposal.md for the motivation. The 860C UI code already compiles on a host: `firmware/common/src` (without `fault.c`, which has ARM `bkpt` assembly) plus `battery_gui.c`, `mainscreen-850.c`, `lcd.c` and `uart.c` from `firmware/860C_850C/src` leave only these symbols undefined:

| Group | Symbols | Provided on hardware by |
|---|---|---|
| LCD | `display_8x0C_lcd_init`, `gui` | `ugui_driver/ugui_display_8x0c.c` |
| Backlight | `TIM_SetCompare2` | SPL, TIM3 PWM (`timers.c`) |
| Buttons | `GPIO_ReadInputDataBit` | SPL GPIO (`pins.c`) |
| Time | `get_time_base_counter_1ms`, `RTC_GetCounter`, `rtc_get_time`, `rtc_set_time`, `rtc_get_time_since_startup`, `ui32_seconds_since_startup`, `ui32_seconds_at_startup` | `timers.c`, `rtc.c` |
| EEPROM | `eeprom_hw_init`, `eeprom_write`, `flash_read_words`, `flash_write_words` | `eeprom-hw.c` |
| UART | `usart1_get_rx_buffer`, `usart1_received_package`, `usart1_reset_received_package`, `usart1_start_dma_transfer` | `usart1.c` (below the compiled `uart.c`) |
| Power, ADC | `system_power`, `adc_light_sensor_get` | `pins.c`, `adc.c` |
| 100 ms tick | `Display850C_rt_processing_start`, `Display850C_rt_processing_stop` | `timers.c` (TIM4) |

`main.c` runs `main_idle()` when more than 20 ms passed since the last run; TIM4 calls `rt_processing()` every 100 ms; `screen_clock()` stops TIM4 around `copy_rt_to_ui_vars()`. `lcd_power_off()` calls `system_power(0)` and then `while(1);`. The firmware's own motor simulation (`MOTOR_INIT_SIMULATING`) is dead code on the 860C. Another change is hardening `usart1.c` at the same time, so the simulator must not depend on that file.

## Goals / Non-Goals

**Goals:**
- Run the firmware UI sources unchanged, including the real protocol handshake and parser, so what the simulator shows is what the display would show for the same inputs.
- One platform layer for native, web and headless builds; the native build is debuggable (lldb, sanitizers).
- Scriptable and deterministic headless runs for tests and CI.

**Non-Goals:**
- Cycle accuracy, CPU or peripheral register emulation, or running the ARM binary.
- Simulating the motor controller firmware or bike physics beyond simple input-to-frame encoding.
- 850C, 850C_2021 and SW102 builds (the V12/V13 860C variants only differ in pin macros, which the simulator takes from `pins.h`, but they are not tested).
- Changing firmware sources to make simulation easier.

## Decisions

**1. Simulator lives in `simulator/` at the repository root.** The firmware Makefile collects sources with `find spl ugui_driver *.c` in `firmware/860C_850C/src`, and the release scripts work inside `firmware/`. A top-level directory can never be picked up by the ARM build. Alternative `firmware/sim/` was rejected because it mixes host code into the firmware tree.

**2. Replace the hardware layer at the function level, not the register level.** The simulator implements the ~25 functions above plus the init functions `main()` calls (`pins_init`, `adc_init`, `systick_init`, `usart1_init`, `rtc_init`, `timer3_init`, `timer4_init`) with the same names. The SPL headers are still included by the firmware, so GPIO and timer arguments are the real `GPIOC`/`TIM3` constants; the simulator compares them but never dereferences them. Register-level emulation (compiling `usart1.c`, `rtc.c`, `eeprom-hw.c` against fake peripherals) was rejected: those files busy-wait on hardware flags and read flash through absolute addresses, so they would need source changes.

**3. ARM type rules for firmware units only.** ARM GCC uses unsigned plain `char` and short enums (checked: `sizeof(enum{A,B}) == 1` with the STM32CubeCLT 14.3 toolchain). The firmware and simulator-core units are compiled with `-funsigned-char -fshort-enums -std=c99`, the SDL and headless front ends without them, because `-fshort-enums` changes the SDL ABI. The front ends talk to the core only through an `int`-based API (`sim_api.h`). `long` stays 64-bit in the native build; the WebAssembly build is ILP32 like the Cortex-M3.

**4. Cooperative virtual-time scheduler.** `sim_advance(ms)` steps a 1 ms virtual clock. Per step: SysTick counter, motor UART slot (every 50 ms), RTC second, TIM4 counter (only while enabled; `rt_processing()` at 100), then `main_idle()` when `now - last > 20`. This is the same ordering the hardware produces when interrupts are short. Firmware code takes no virtual time, so timing that depends on CPU load (the real `main_idle()` takes about 11 ms) is not reproduced. Threads or ASYNCIFY are not needed, so the browser build is a plain `emscripten_set_main_loop` callback.

**5. Power-off with `longjmp`.** `system_power(0)` marks the display off and `longjmp`s back to `sim_advance()`, which is the only entry into firmware code. The firmware's `while(1);` is never reached and no firmware file changes. Emscripten supports `setjmp`/`longjmp` by default. Powering on again restarts the program (native: `execvp` of the own binary with the same `--flash` and `--scale` options, without the one-time options `--fresh`, `--rtc`, `-c` and script files; web: `location.replace(location.pathname)`, a reload without the `?c=` start commands), because RAM state must start from the C initializers and restoring `.data`/`.bss` in-process is not portable.

**6. Frame-level UART.** `uart.c` is compiled unchanged; the simulator implements the four `usart1_*` functions. `usart1_start_dma_transfer(len)` hands the first `len` bytes of `ui8_usart1_tx_buffer` to the motor model. Motor frames are checked with an independent CRC-16/MODBUS implementation and copied into the RX buffer only when the "received" flag is clear, as the ISR does. The motor-side 29-byte transmission with stale tail bytes and the byte-level ISR state machine are not simulated; that keeps the simulator independent of the `usart1.c` hardening work.

**7. Flash-level EEPROM.** The simulator re-implements the two-page algorithm of `eeprom-hw.c` over a 4 KB half-word array with flash rules (erase to 0xFFFF, program only erased half-words). The persistent blob is the 4096-byte flash image followed by a 32-byte backup-domain trailer (magic `860CBKP1`, BKP_DR1 value, RTC counter, host epoch seconds). Native: a file, written after each flash erase/program burst and on exit; web: `localStorage["sim860c.flash"]` as base64. Keeping the raw flash image (instead of saving `eeprom_data_t`) keeps the page-rotation and write-ID logic in play and lets developers compare with a flash dump of a real display.

**8. Shared SDL2 front end with a software surface.** The native and web builds use the same `frontend_sdl.c`: an SDL window surface (no SDL renderer, no GL), into which the frame buffer is blitted with integer scaling and backlight dimming, plus a side panel with four clickable buttons. On the web this becomes a 2D canvas via Emscripten's SDL2 port (`-sUSE_SDL=2`), which avoids WebGL problems in headless browsers. Status text goes to the window title (native) and to the HTML page (web); the panel labels are drawn with the firmware's own uGUI `FONT_10X16` bitmap, so no font library is needed.

**9. One command language.** `sim_command(line)` parses commands into a queue that `sim_advance()` drains; `wait N` blocks the queue for N ms of virtual time and `press b N` expands to hold, wait, release. Headless scripts, native standard input (non-blocking poll), the web controls (`Module.ccall("sim_command", ...)`) and the web `?c=` URL parameter (passed to `main` as `-c`) use the same function, so every action available in the UI can be scripted.

**10. Simulated motor.** A small state machine that follows the motor-side specs (`display-protocol/session-handshake`, `periodic-frame`, `fault-reporting` of `j0bro/TSDZ2-Smart-EBike-860C`): ALIVE each 50 ms slot before first contact, one reply per received frame in the next slot, init status 0/1/2 with a 1.0 s delay, system-state bit 0 until the first delay ends, latched error bits, communication loss after 31 empty slots. Telemetry comes from user inputs; duty cycle, ERPS, FOC angle and hall states are derived with simple formulas and are documented as synthetic.

**11. Headless build and PNG writer.** `frontend_headless.c` runs scripts with no SDL dependency, so CI needs only a C compiler. PNG files use stored (uncompressed) deflate blocks with CRC-32 and Adler-32 written by the simulator (about 460 KB per screenshot), which avoids a zlib or libpng dependency.

**12. Build with a plain Makefile.** The repository uses Make. `simulator/Makefile` includes `firmware/common/Makefile.common` to get the same `VERSION_STRING` and motor version defines, and has the targets `native`, `headless`, `asan`, `web`, `test`, `test-asan`, `layout-check`, `clean`. Objects go to `build/obj/<variant>/`, so `build/web/` holds only the published `index.html`, `index.js` and `index.wasm`. The compiler is clang (see decision 14). Emscripten flags: `-O2 -sUSE_SDL=2 -sSTACK_SIZE=1MB -sINITIAL_MEMORY=32MB`, a custom shell page, and `sim_command`/`sim_status_json` exported.

**13. CI with official actions only.** The workflow installs Emscripten from `emscripten-core/emsdk` at a pinned tag (the version used during development, 7.0.5) instead of a third-party setup action, runs the headless smoke test and the web build, and on `master` uploads `simulator/build/web` with `actions/upload-pages-artifact` and deploys with `actions/deploy-pages`. It does not use `actions/configure-pages` with enablement, so it never changes repository settings.

**14. Cortex-M3 integer division on every host.** The firmware divides by zero in normal operation (`mainscreen.c:2296` with zero battery and pedal power, `state.c:677-678` with zero trip distance, `utils.c:49`). The Cortex-M3 `UDIV`/`SDIV` return 0 and the firmware continues; x86 raises SIGFPE (checked: the headless build without this decision stops with "Floating point exception" during boot in an x86_64 Ubuntu container) and WebAssembly traps. The native and web builds therefore compile each firmware unit to LLVM IR at `-O0` (without `optnone`), `tools/cm3_div.py` replaces each `udiv`/`sdiv`/`urem`/`srem` whose divisor is not a literal other than 0 and -1 with a call to `sim_cm3div.c` (quotient 0 and remainder = dividend for a zero divisor, `INT_MIN / -1 = INT_MIN`), and the IR is then compiled with the variant's optimization. Rewriting before optimization also stops the optimizer from using the undefined behaviour. The script stops the build on a division it cannot rewrite. The ASan/UBSan variant keeps the plain divisions so UBSan reports them. Rejected: changing firmware sources (out of scope), a SIGFPE handler that skips the instruction (x86-only, fragile), post-processing the `.wasm` (Binaryen no longer has a clamping trap mode) and WebAssembly only (leaves x86 hosts broken).

**15. No call to the C library `time()`.** `mainscreen.c` defines a global `void time(void)`, which the linker uses for every `time` reference in the program. The simulator reads the host clock with `clock_gettime` (native) and `emscripten_date_now` (web). `wasm-ld` still warns about the signature mismatch with the unused C library definition; the Makefile documents the warning.

## Risks / Trade-offs

- [Native LP64 differs from the ARM ILP32 model] → The web build is ILP32. In the compiled set, `long` appears in the uGUI `UG_U32`/`UG_S32` typedefs and in `%ld`/`%lu` formats for `int32_t` values in `screen.c`; pointer-to-integer casts exist only in the excluded `fault.c`. The README states the limit.
- [Timing differs from hardware because firmware code takes zero time] → The schedule keeps the firmware's own periods (main loop > 20 ms, 100 ms tick); UI timing that depends on CPU load must still be checked on a display.
- [Frame-level UART hides byte-level receive defects] → Protocol robustness is out of scope; the `display-motor-uart-protocol` capability and the `usart1.c` work cover it.
- [Firmware bugs found by sanitizers] → The ASan variant is built with `-fsanitize-recover` and `make test-asan` runs with `halt_on_error=0`, so it lists every finding once instead of stopping at the first. Findings are reported in the README, not fixed here.
- [Host C library differs from newlib-nano] → Seen in practice: `mainscreen.c:1483` uses the invalid conversions `%k%m`; macOS prints `125km`, musl (web) prints `125`. The README lists it; the display result is not verified.
- [Browser local storage can be cleared by the user or be unavailable] → The simulator then starts as a new display; the "Reset to first boot" action does the same on purpose.
- [Reboot by reload or re-exec loses unsaved UI state of the front end] → Only slider positions are lost; firmware state is defined by the flash image, as on the real display.
- [Emscripten SDL2 port download during CI] → The port is fetched by the pinned emsdk version; a network failure only fails the run.

## Migration Plan

New files only. To publish, a repository administrator sets Settings → Pages → Build and deployment → Source to "GitHub Actions" once; then a push to `master` (or a manual run) deploys. Rollback: disable the workflow or Pages; no firmware artifact depends on the simulator.
