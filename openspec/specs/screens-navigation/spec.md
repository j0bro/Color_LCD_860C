# Screens and Navigation Specification

## Purpose
Baseline of the AS-BUILT screens and screen navigation of the 860C build (`DISPLAY_860C`, `_V12`, `_V13`) of the TSDZ2 OSF color display firmware (firmware version string `0.20.1C-5.2`, expected motor firmware 0.21.52): boot and power-off behavior, the screen list and the user actions that move between screens, the display refresh cycle, the fixed (non-customizable) main-screen elements, and the error, fault and warning messages. Code is the source of truth; this document records what the firmware does today, including quirks. 850C differences are noted where relevant; the SW102 is out of scope. Menu contents belong to `config-menus`, customizable fields to `configurable-fields`, button event definitions to `buttons-hotkeys`, and UART frames to `display-motor-uart-protocol`.

## Requirements

### Requirement: Power-on initialization order
The display SHALL initialize hardware in a fixed order at power-on and then show the boot screen before entering its 20 ms main loop.

#### Scenario: Startup sequence in main()
- **WHEN** the display is powered on
- **THEN** it runs, in this order: `SetSysClockTo128Mhz` (HSE 8 MHz x16 = 128 MHz), WWDG peripheral reset released, (only with `USE_WITH_BOOTLOADER`) vector table relocated to 0x5000, `pins_init`, `adc_init`, `system_power(1)`, `systick_init`, `usart1_init`, `eeprom_init`, `rtc_init`, `timer3_init` (backlight PWM), `lcd_init`, `timer4_init` (100 ms real-time tick), `screen_init`, `screenShow(&bootScreen)`
- **AND** `lcd_init` fills the LCD black and calls `set_lcd_backlight()` so the backlight is on before the boot screen is drawn

_Source: `firmware/860C_850C/src/main.c:36-61` `main()`; `firmware/860C_850C/src/lcd.c:50-56` `lcd_init()`; `firmware/860C_850C/src/pins.c:75-90` `system_power()`_

### Requirement: Boot screen content
The display SHALL show a boot screen containing a fixed product text block, the firmware version string and a motor-status line.

#### Scenario: Static boot texts
- **WHEN** the boot screen is shown on a 860C build
- **THEN** it shows these fields, all left-aligned at x=0

| Field | Text | Font | y |
|---|---|---|---|
| `bootHeading` | `OpenSource EBike` | REGULAR (16x26) | `YbyEighths(1)` = 60 |
| `bootURL_1` | `www.github.com/` | SMALL (10x16) | -20 |
| `bootURL_2` | `OpenSource-EBike-Firmware` | SMALL | -6 |
| `bootStatus1` | `Keep pedals and brakes free` | SMALL | `YbyEighths(4)` = 240 |
| `bootFirmwareVersion` | `860C firmware version:` (850C builds: `850C firmware version:`) | SMALL | `YbyEighths(6)` = 360 |
| `bootVersion` | `VERSION_STRING` = `0.20.1C-5.2` | SMALL | -8 |
| `bootStatus2` | dynamic status text (see boot status requirements) | SMALL | `YbyEighths(7)` = 420 |

- Negative y values are used by the layout engine; their pixel resolution is **[UNVERIFIED]** (not traced in `renderLayouts`).

_Source: `firmware/common/src/mainscreen.c:345-459` `bootHeading`…`bootScreen`; `firmware/common/include/screen.h:575-576` `YbyEighths`; `firmware/common/Makefile.common:11` `VERSION_STRING`_

### Requirement: Boot status line messages
The display SHALL write the motor-initialization progress into the `bootStatus2` line of the boot screen using fixed strings.

#### Scenario: Status strings set by motor_init()
- **WHEN** `motor_init()` runs (every 100 ms from `rt_processing()`) and changes state
- **THEN** `bootStatus2` shows one of the following

| Text | Set when |
|---|---|
| `Wait TSDZ2` | first call of `motor_init()` (860C always; simulation is disabled) |
| `Error brakes or comms` | 500 ticks (~50 s) without a motor ALIVE frame in `MOTOR_INIT_WAIT_MOTOR_ALIVE` |
| `Error RX line` | 500 ticks without a firmware-version frame in `MOTOR_INIT_WAIT_MOTOR_FIRMWARE_VERSION` |
| `TSDZ2 firmware error` | motor firmware version rejected |
| `Error set config` | 500 ticks without configuration acknowledge |
| `TSDZ2 firmware: %u.%u.%u` | state `WAIT_GOT_CONFIGURATIONS_OK` or `READY` while the ON/OFF button is still held (major.minor.patch from the motor) |

- **Quirk:** the text is only overwritten on these events, so `Error brakes or comms` stays on screen until a later status text replaces it.

_Source: `firmware/common/src/state.c:1596-1730` `motor_init()`; `firmware/common/src/mainscreen.c:360-382` `bootScreenOnPreUpdate()`_

### Requirement: Wait for motor ALIVE frame
The display SHALL wait indefinitely for an ALIVE frame from the motor controller before requesting the motor firmware version.

#### Scenario: Motor answers
- **WHEN** state is `MOTOR_INIT_WAIT_MOTOR_ALIVE` and a frame of type `FRAME_TYPE_ALIVE` (0) is received
- **THEN** state becomes `MOTOR_INIT_GET_MOTOR_FIRMWARE_VERSION`

#### Scenario: Motor silent
- **WHEN** no ALIVE frame arrives for 500 `motor_init()` ticks (~50 s)
- **THEN** `bootStatus2` shows `Error brakes or comms` and state returns to `MOTOR_INIT_GET_MOTOR_ALIVE`, restarting the wait (infinite retry, the boot screen is never left)

_Source: `firmware/common/src/state.c:1630-1643` `motor_init()`; `firmware/common/src/state.c:1395-1398` `communications()`_

### Requirement: Motor firmware version request and timeout
The display SHALL request the motor firmware version after the ALIVE frame and treat a missing reply as a terminal boot error.

#### Scenario: Version reply received
- **WHEN** state is `MOTOR_INIT_WAIT_MOTOR_FIRMWARE_VERSION` and a `FRAME_TYPE_FIRMWARE_VERSION` frame arrives
- **THEN** the display stores motor major/minor/patch from payload bytes 4/5/6, stores payload byte 3 into `rt_vars.ui8_error_states`, and state becomes `MOTOR_INIT_GOT_MOTOR_FIRMWARE_VERSION`

#### Scenario: No version reply
- **WHEN** 500 ticks (~50 s) pass while the display re-sends `FRAME_TYPE_FIRMWARE_VERSION` every tick
- **THEN** `bootStatus2` shows `Error RX line` and state becomes `MOTOR_INIT_ERROR_GET_FIRMWARE_VERSION`, which is terminal (`motor_init()` no longer runs; the boot screen is never left; only a power cycle recovers)

_Source: `firmware/common/src/state.c:1644-1657` `motor_init()`; `firmware/common/src/state.c:1535-1543` `communications()`_

### Requirement: Motor firmware version acceptance rule
The display SHALL accept the motor only when its firmware is 0.21.x with patch 43 or higher.

#### Scenario: Accepted version
- **WHEN** the reported motor version has major == 0, minor == 21 and patch >= 43 (and the compile-time `TSDZ2_FIRMWARE_PATCH` (52) is >= 43)
- **THEN** state advances to `MOTOR_INIT_SET_CONFIGURATIONS`

#### Scenario: Rejected version
- **WHEN** the reported motor version does not satisfy the rule above (for example 0.20.x, 0.21.42 or 1.x.x)
- **THEN** `bootStatus2` shows `TSDZ2 firmware error`, state becomes `MOTOR_INIT_ERROR_FIRMWARE_VERSION` (terminal), the boot screen is never left and no configuration is sent

- The build-time expected version is 0.21.52 (`TSDZ2_FIRMWARE_MAJOR/MINOR/PATCH`); the exact-patch comparison is commented out in code, so it is not enforced.
- **Quirk:** `FAULT_TSDZ2_WRONG_FIRMWARE` (7) exists in `fault.h` but is not used for this case.

_Source: `firmware/common/src/state.c:1659-1672` `motor_init()`; `firmware/common/Makefile.common:14-16`; `firmware/common/include/fault.h`_

### Requirement: Motor configuration handshake during boot
The display SHALL send its configuration to the motor and wait for the motor status to report the configuration as accepted before leaving the boot state machine.

#### Scenario: Configuration accepted
- **WHEN** state is `WAIT_CONFIGURATIONS_OK`/`WAIT_GOT_CONFIGURATIONS_OK` and the sub-machine cycles CONFIG_SEND_CONFIG → GET_STATUS → CHECK_STATUS
- **THEN** motor status `GOT_CONFIG` (1) moves state to `WAIT_GOT_CONFIGURATIONS_OK` and motor status `INIT_OK` (2) moves state to `MOTOR_INIT_READY` (13)
- **AND** while status is `RESET` (0) the configuration frame is re-sent every 5 checks

#### Scenario: Configuration not accepted
- **WHEN** 500 ticks (~50 s, restarted at every entry into `MOTOR_INIT_SET_CONFIGURATIONS`) pass in the configuration handshake states without reaching READY
- **THEN** `bootStatus2` shows `Error set config` and state becomes `MOTOR_INIT_ERROR_SET_CONFIGURATIONS` (11)
- **AND** the status bar of the main screens shows `Error set config` in red blinking (see "Motor initialization messages in the status bar")
- **Quirk:** `motor_init()` still runs in state 11 but has no case for it, so the state is never left; a power cycle is required.

_Source: `firmware/common/src/state.c:1674-1730` `motor_init()`; `firmware/common/include/state.h:75-102` `motor_init_state_t`_

### Requirement: Motor initialization state enumeration
The display SHALL track motor initialization with a single state variable whose values are fixed.

#### Scenario: State values
- **WHEN** `g_motor_init_state` changes
- **THEN** it takes one of these values

| Value | Name |
|---|---|
| 0 | `MOTOR_INIT_GET_MOTOR_ALIVE` |
| 1 | `MOTOR_INIT_WAIT_MOTOR_ALIVE` |
| 2 | `MOTOR_INIT_GET_MOTOR_FIRMWARE_VERSION` |
| 3 | `MOTOR_INIT_WAIT_MOTOR_FIRMWARE_VERSION` |
| 4 | `MOTOR_INIT_GOT_MOTOR_FIRMWARE_VERSION` |
| 5 | `MOTOR_INIT_ERROR_GET_FIRMWARE_VERSION` |
| 6 | `MOTOR_INIT_RECEIVED_MOTOR_FIRMWARE_VERSION` |
| 7 | `MOTOR_INIT_ERROR_FIRMWARE_VERSION` |
| 8 | `MOTOR_INIT_SET_CONFIGURATIONS` |
| 9 | `MOTOR_INIT_WAIT_CONFIGURATIONS_OK` |
| 10 | `MOTOR_INIT_WAIT_GOT_CONFIGURATIONS_OK` |
| 11 | `MOTOR_INIT_ERROR_SET_CONFIGURATIONS` |
| 12 | `MOTOR_INIT_ERROR` |
| 13 | `MOTOR_INIT_READY` |
| 14 | `MOTOR_INIT_SIMULATING` |

- Initial value is `MOTOR_INIT_GET_MOTOR_ALIVE`. States 6 and 12 are never assigned in the files read (**[UNVERIFIED]** by exhaustive grep only of `state.c`/`mainscreen.c`).

_Source: `firmware/common/include/state.h:75-102`; `firmware/common/src/state.c:66`_

### Requirement: Boot screen exit on ON/OFF release
The display SHALL leave the boot screen only when the motor reaches the configured state and the ON/OFF button is released.

#### Scenario: Boot completes
- **WHEN** state is `WAIT_GOT_CONFIGURATIONS_OK`, `READY` or `SIMULATING` and `buttons_get_onoff_state() == 0`
- **THEN** all button events are cleared and `showNextScreen()` is called, which shows a main screen (see "First main screen shown after boot")

#### Scenario: Power button still held
- **WHEN** the same states hold but the ON/OFF button is still pressed (the power-on press)
- **THEN** the boot screen stays and, in `WAIT_GOT_CONFIGURATIONS_OK`/`READY`, shows `TSDZ2 firmware: <major>.<minor>.<patch>` in `bootStatus2`

#### Scenario: Any error state
- **WHEN** state is any error state or any pre-configuration state
- **THEN** `bootScreenOnPreUpdate()` does nothing and the boot screen remains ("any error state will block here")

_Source: `firmware/common/src/mainscreen.c:360-382` `bootScreenOnPreUpdate()`_

### Requirement: Buttons ignored until first ON/OFF release
The display SHALL ignore all button events after power-on until the ON/OFF button has been released once.

#### Scenario: First release
- **WHEN** `handle_buttons()` first sees `buttons_get_onoff_state() == 0`
- **THEN** it clears the ON/OFF click, long-click and click+long-click events and from then on dispatches button events to the screens

#### Scenario: Before first release
- **WHEN** the ON/OFF button is still held from power-on
- **THEN** `buttons_events` are not dispatched, so the power-on long press cannot trigger power-off

_Source: `firmware/common/src/mainscreen.c:1744-1785` `handle_buttons()` (`firstTime`)_

### Requirement: Simulation mode availability
The display SHALL NOT enter motor simulation mode on 860C builds.

#### Scenario: 860C build
- **WHEN** `motor_init()` runs its one-time check on `DISPLAY_860C`, `_V12` or `_V13`
- **THEN** `sim` is hard-coded to 0 and the boot status is `Wait TSDZ2`

#### Scenario: 850C build
- **WHEN** the same check runs on `DISPLAY_850C`/`_2021`
- **THEN** a display-ADC battery voltage below 14.0 V (`MIN_VOLTAGE_10X` = 140) selects `MOTOR_INIT_SIMULATING` and `bootStatus2` shows `SIMULATING TSDZ2!`

_Source: `firmware/common/src/state.c:1594-1627` `motor_init()`_

### Requirement: Wheel speed forced to zero until motor data stabilizes
The display SHALL show a wheel speed of 0 until 5 seconds after the motor reached the READY state.

#### Scenario: Stabilization delay
- **WHEN** state is `READY` or `SIMULATING` and `rt_first_time_management()` has counted more than 50 ticks of 100 ms
- **THEN** `ui8_g_motorVariablesStabilized` becomes 1 (it is never cleared again)

#### Scenario: Before stabilization
- **WHEN** `ui8_g_motorVariablesStabilized == 0`
- **THEN** `wheel_speed()` computes the displayed integer and decimal digits from a speed of 0

- **Quirk:** the 5 s counter is a function-static that is never reset, so after a configuration re-send (returning to READY) speed is not blanked again.

_Source: `firmware/common/src/state.c:859-905` `rt_first_time_management()`; `firmware/common/src/mainscreen.c:759-788` `wheel_speed()`_

### Requirement: Screen inventory
The display SHALL provide exactly these screens: a boot screen, three main screens, a configuration screen and a fault screen.

#### Scenario: Screen objects
- **WHEN** the firmware is built for the 860C
- **THEN** the screens are

| Screen object | Role | Reachable by |
|---|---|---|
| `bootScreen` | splash and motor-init progress | power-on (`main()`) |
| `mainScreen1` | main screen 1 (custom fields 1-4, graph 1) | next-screen action |
| `mainScreen2` | main screen 2 (custom fields 5-8, graph 2) | next-screen action |
| `mainScreen3` | main screen 3 (custom fields 9-12, graph 3) | next-screen action |
| `configScreen` | configuration menus (content: `config-menus`) | enter-configuration action |
| `faultScreen` | fatal fault / assert display | `app_error_fault_handler()` only |

- There is no other information, trip, performance or graph page; the main screens differ only in their customizable fields and graph (see `configurable-fields`).

_Source: `firmware/860C_850C/src/mainscreen-850.c:487` `screens[]`; `firmware/common/src/configscreen.c` `configScreen`; `firmware/common/src/fault.c:37` `faultScreen`_

### Requirement: Main screen cycle order
The display SHALL cycle the main screens in the fixed order mainScreen1, mainScreen2, mainScreen3 and wrap around.

#### Scenario: Next screen
- **WHEN** `showNextScreen()` is called and the configuration flag is not set
- **THEN** `g_showNextScreenIndex` is incremented, wrapping to 0 when `screens[]` reaches its NULL terminator, and `screenShow(screens[g_showNextScreenIndex])` is called

#### Scenario: Return from configuration
- **WHEN** `showNextScreen()` is called while `ui8_configuration_flag == 1`
- **THEN** the index is not incremented, the flag is cleared, and the same main screen as before the configuration is shown again

_Source: `firmware/common/src/mainscreen.c:1691-1703` `showNextScreen()`; `firmware/860C_850C/src/mainscreen-850.c:487` `screens[]`_

### Requirement: First main screen shown after boot
The display SHALL show, after boot, the screen that follows the index restored from EEPROM.

#### Scenario: Restore logic
- **WHEN** boot completes and `showNextScreen()` is called
- **THEN** `g_showNextScreenIndex` (loaded from `m_eeprom_data.showNextScreenIndex`, default 0) is incremented before use
- **AND** EEPROM stores `g_showNextScreenPreviousIndex`, i.e. the index BEFORE the last `showNextScreen()` call

#### Scenario: Observable consequences
- **WHEN** the EEPROM holds defaults (index 0)
- **THEN** the first screen after boot is `mainScreen2`, not `mainScreen1`
- **AND** if the last use ended on a screen reached by a next-screen press, the same screen is restored at the next boot
- **AND** if the session visited the configuration screen and left it (which sets previous = current index), the next boot shows the screen AFTER the last viewed one (**[UNVERIFIED]** at runtime, derived by reading code)

_Source: `firmware/common/src/eeprom.c:249,881,1195`; `firmware/common/src/mainscreen.c:1691-1703` `showNextScreen()`_

### Requirement: Next-screen user action
The display SHALL advance to the next main screen on a short press of the ON/OFF button when the motor is ready and the assist level is above 0.

#### Scenario: Assist level above 0
- **WHEN** `SCREENCLICK_NEXT_SCREEN` (= `ONOFF_CLICK` on 860C and 850C) occurs, state is `MOTOR_INIT_READY` or `SIMULATING`, and `ui8_assist_level != 0`
- **THEN** `showNextScreen()` is called and the riding-mode selection flag is cleared

#### Scenario: Assist level 0
- **WHEN** the same event occurs with `ui8_assist_level == 0`
- **THEN** no screen change happens; `ui8_set_riding_mode` is toggled instead (see "Riding mode selection at assist level 0")

#### Scenario: Motor not ready
- **WHEN** the event occurs in any other motor-init state (for example during a configuration re-send)
- **THEN** it is not handled by the next-screen logic and nothing changes

_Source: `firmware/common/src/mainscreen.c:1705-1741` `appwide_onpress()`; `firmware/common/include/screen.h:598` `SCREENCLICK_NEXT_SCREEN`_

### Requirement: Riding mode selection at assist level 0
The display SHALL let the user choose the riding mode with the UP and DOWN buttons after a short ON/OFF press at assist level 0.

#### Scenario: Selecting a riding mode
- **WHEN** `ui8_set_riding_mode == 1` and `ui8_assist_level == 0` and UP_CLICK / DOWN_CLICK occurs
- **THEN** `ui8_riding_mode` changes by +1 (5 wraps to 1) / -1 (1 wraps to 5) and the status bar shows the mode name (see "Riding-mode banner")

#### Scenario: Leaving selection
- **WHEN** ON/OFF is short-pressed again at assist level 0
- **THEN** `ui8_set_riding_mode` toggles back to 0; it is also cleared when the next-screen action runs at assist level > 0

_Source: `firmware/common/src/mainscreen.c:657-713` `mainScreenOnPress()`; `firmware/common/src/mainscreen.c:1705-1741` `appwide_onpress()`_

### Requirement: Entering the configuration screen
The display SHALL open the configuration screen on the ON/OFF+UP+DOWN long press, or on the M long press (860C) when the assist level is above 0.

#### Scenario: Enter via hotkey
- **WHEN** `SCREENCLICK_ENTER_CONFIGURATIONS` (= `ONOFFUPDOWN_LONG_CLICK`), or `SCREENCLICK_START_CUSTOMIZING` (860C: `M_LONG_CLICK`; 850C: `UPDOWN_LONG_CLICK`) with `ui8_assist_level != 0`, is received and not consumed by an earlier handler
- **THEN** `ui8_configuration_flag` is set to 1, `update_last_errors()` runs, `offroad_or_street_edit_mode` is set to 1 (rt and ui), `copy_street_to_bike()` runs, and `screenShow(&configScreen)` is called

#### Scenario: M long press at assist level 0
- **WHEN** `M_LONG_CLICK` occurs with `ui8_assist_level == 0`
- **THEN** it is consumed by `onPressCustomizing()` (customizable-field editing, see `configurable-fields`) instead of opening the configuration screen

- Unlike next-screen, entering configuration is not gated on `MOTOR_INIT_READY`.
- The configuration password flow (`password_check()`) belongs to `config-menus`.

_Source: `firmware/common/src/mainscreen.c:1705-1741` `appwide_onpress()`; `firmware/common/src/screen.c:2153-2169` `screenOnPress()`; `firmware/common/include/screen.h:599-601`_

### Requirement: Leaving the configuration screen
The display SHALL leave the configuration screen when the top-level scrollable menu is exited and return to the main screen that was active before.

#### Scenario: Exit via ON/OFF
- **WHEN** the user exits the top-level scrollable with `SCREENCLICK_EXIT_SCROLLABLE` (860C: `ONOFF_CLICK`; 850C: `ONOFF_LONG_CLICK`)
- **THEN** `exitScrollable()` calls `showNextScreen()` with `ui8_configuration_flag == 1`, which re-shows the same main screen
- **AND** `configExit()` runs as the screen `onExit`

#### Scenario: Exit of a sub-menu
- **WHEN** the same event occurs inside a nested scrollable
- **THEN** only the parent scrollable is shown again and the screen is redrawn (no screen change)

_Source: `firmware/common/src/screen.c:425-447` `exitScrollable()`; `firmware/common/src/screen.c:1988-1992` `onPressScrollable()`; `firmware/common/src/configscreen.c:650-662` `configExit()`_

### Requirement: Configuration re-sent to motor on leaving configuration
The display SHALL re-send its configuration to the motor and save settings when the configuration screen is left.

#### Scenario: Exit actions
- **WHEN** `configExit()` runs
- **THEN** it calls `prepare_torque_sensor_calibration_table()` (`rt_processing_start()`), `eeprom_write_variables()`, `set_conversions()` and `update_battery_power_usage_label()`
- **AND** if state is `MOTOR_INIT_READY` it sets `MOTOR_INIT_SET_CONFIGURATIONS`, so the status bar shows `Motor init` (yellow) while the handshake runs and PERIODIC frames are not sent until READY again

- `configPreUpdate()` calls `set_conversions()` on every update so unit changes apply immediately.

_Source: `firmware/common/src/configscreen.c:642-678`; `firmware/common/src/state.c:1557-1558` `communications()`_

### Requirement: Button dispatch order
The display SHALL offer each button event first to the active editable, then the active scrollable, then customization, then the current screen, then the application-wide handler.

#### Scenario: Order of handlers
- **WHEN** `handle_buttons()` (every 20 ms) finds events
- **THEN** `screenOnPress()` tries: active editable → active scrollable → customizing (only if `ui8_assist_level == 0`) → `curScreen->onPress` (`mainScreenOnPress`: alternate field → `anyscreen_onpress` → street mode → UP/DOWN clicks) and only if unhandled `appwide_onpress()` (power-off, next screen, enter configuration)
- **AND** any handled event clears all events

- **Quirk:** `ONOFF_LONG_CLICK` is both the alternate-field STOP key and the power-off key; it powers off only when the virtual-throttle field is not active, because `mainScreenOnPress` runs first.

_Source: `firmware/common/src/screen.c:2153-2169`; `firmware/common/src/mainscreen.c:657-713, 1705-1785`_

### Requirement: Screen switch mechanics
The display SHALL clear the whole screen and redraw the new screen immediately on every screen switch.

#### Scenario: screenShow()
- **WHEN** `screenShow(screen)` is called
- **THEN** the old screen's `onExit` runs, `screenDirty` is set, edit state and customizing selection are reset, `curScreen` is updated, the new `onEnter` runs and `screenUpdate()` is forced immediately

- `panicScreenShow()` is the same without `onExit` and is used by the fault handler and `screenShow()`.

_Source: `firmware/common/src/screen.c:2172-2193` `panicScreenShow()`, `screenShow()`_

### Requirement: Main loop cadence
The display SHALL run its main-loop work every 20 ms and its UI and data update every 100 ms.

#### Scenario: Loop timing
- **WHEN** more than 20 ms have passed on the 1 ms time base
- **THEN** `main_idle()` runs: every 100 ms `automatic_power_off_management()`, every call `handle_buttons()` (which ends with `buttons_clock()`), then `screen_clock()`
- **AND** `screen_clock()` does its work only when at least 100 ms have passed since its last work

- **Quirk:** `ui32_ms_loop_counter_1` in `main()` is never initialized (indeterminate start value).
- Real-time processing (`rt_processing()`) runs from the TIM4 interrupt every 100 ms (period 10000, prescaler 1280 at 128 MHz).

_Source: `firmware/860C_850C/src/main.c:63-76`; `firmware/common/src/mainscreen.c:866-912` `screen_clock()`, `1789-1803` `main_idle()`; `firmware/860C_850C/src/timers.c`_

### Requirement: 100 ms UI update sequence
The display SHALL refresh its UI variables and redraw in a fixed sequence every 100 ms.

#### Scenario: screen_clock() sequence
- **WHEN** a 100 ms UI tick occurs
- **THEN** it runs in order: `rt_processing_stop()`, `password_check()`, `copy_rt_to_ui_vars()`, `rt_processing_start()`, `lcd_main_screen()`, `clock_time()`, `auto_on_off_lights()` (860C), `history_errors_reset()`, `DisplayResetToDefaults()`, `TripMemoriesReset()`, `BatterySOCReset()`, `SetDefaultWeight()`, `DisplayResetBluetoothPeers()`, `batteryTotalWh()`, `batteryCurrent()`, `batteryResistance()`, `motorCurrent()`, `batteryPower()`, `pedalPower()`, `motor_efficiency()`, `remaining_distance()`, `alternatField()`, `thresholds()`, `screenUpdate()`
- **AND** `lcd_main_screen()` runs: `time()`, `walk_assist_state()`, `startup_assist_state()`, `battery_soc()`, `battery_display()`, `warnings()`, `up_time()`, `trip_time()`, `wheel_speed()`

- These updates also run while the boot screen is shown (they only prepare field content); only `warnings()` counters are affected visibly (see "Riding-mode banner").

_Source: `firmware/common/src/mainscreen.c:747-757` `lcd_main_screen()`; `firmware/common/src/mainscreen.c:866-912` `screen_clock()`_

### Requirement: Redraw rules
The display SHALL redraw only fields that changed, except for a full clear when the screen is marked dirty.

#### Scenario: screenUpdate()
- **WHEN** `screenUpdate()` runs
- **THEN** it calls `onPreUpdate`, toggles blink state when due, and if `screenDirty` fills the screen black and calls `onDirtyClean` (draws the static main-screen mask), then renders all fields (all if dirty, otherwise only dirty or blinking ones), calls `onPostUpdate` if anything was drawn, and clears `screenDirty`
- **AND** text fields via `fieldPrintf()` are marked dirty only when the new text differs from the current one

_Source: `firmware/common/src/screen.c:2199-2242` `screenUpdate()`; `firmware/common/src/screen.c:2244-2257` `fieldPrintf()`_

### Requirement: Blink timing
The display SHALL toggle blinking elements every 300 ms.

#### Scenario: Blink period
- **WHEN** `screenUpdate()` has run a multiple of `BLINK_INTERVAL_MS / UPDATE_INTERVAL_MS` = 300/100 = 3 times
- **THEN** `blinkOn` toggles and blinking fields redraw: visible for 300 ms, hidden for 300 ms (600 ms period)

- Only the status-bar field blinks among the fixed elements, and only when its color is `ColorError`. Forced `screenUpdate()` calls in `panicScreenShow()` also advance the counter.

_Source: `firmware/common/src/screen.c:2208-2214`; `firmware/common/include/screen.h:165,171`; `firmware/common/src/mainscreen.c:1201-1207` `setWarning()`_

### Requirement: Static main-screen mask
The display SHALL draw a fixed mask of separator lines and the speed-unit label on every main screen.

#### Scenario: Mask drawing
- **WHEN** a main screen is shown or its static mask is redrawn (`onDirtyClean`)
- **THEN** it draws horizontal lines at y = 33, 155, 235 and 315 (x 0..319) and a vertical line at x = 159 (y 156..314) in `MAIN_SCREEN_FIELD_LABELS_COLOR` (white smoke)
- **AND** it writes `KM/H` (when `ui8_units_type == 0`) or `MPH` (otherwise) at (265, 46) in the 10x16 font

- The mask is also redrawn after street-mode toggling and after alternate-field transitions (`mainScreenOnDirtyClean()` calls).

_Source: `firmware/860C_850C/src/mainscreen-850.c:40-88` `mainScreenOnDirtyClean()`_

### Requirement: ASSIST label and street-mode color
The display SHALL draw the label `ASSIST` at (14, 46) and color it by street-mode state.

#### Scenario: Label colors
- **WHEN** the mask is drawn and the assist field is visible
- **THEN** `ASSIST` is drawn in label color when street mode is enabled or the street-mode function is disabled, and in `C_ORANGE_RED` when the street-mode function is enabled but street mode is currently off

#### Scenario: Alternate field visible
- **WHEN** the alternate (virtual throttle) field is visible
- **THEN** the label area is overwritten with six spaces and no `ASSIST` text is shown

- **Quirk:** `assist_color` is uninitialized if the assist field is not visible while the street-mode function is enabled (no effect in practice because that case shows the alternate field instead).

_Source: `firmware/860C_850C/src/mainscreen-850.c:52-87` `mainScreenOnDirtyClean()`_

### Requirement: Assist level indicator
The display SHALL show the current assist level as a large centered number at the left of the speed area.

#### Scenario: Assist level field
- **WHEN** a main screen is shown and the alternate field is not active
- **THEN** `assistLevelField` (`ui_vars.ui8_assist_level`) is drawn at x=0, y=77, width 91 in the BIG_NUMBERS font (45x72), centered, without label or units

- The default number of assist levels is 9 (`DEFAULT_VALUE_NUMBER_OF_ASSIST_LEVELS`); the value range is in `config-menus`.

_Source: `firmware/860C_850C/src/mainscreen-850.c:134-192` (`mainScreen1` layout; `mainScreen2`/`mainScreen3` at 251 and 368 repeat it); `firmware/common/src/mainscreen.c:142`; `firmware/common/include/eeprom.h:265`_

### Requirement: Assist level change by UP and DOWN
The display SHALL change the assist level by one step per UP or DOWN click on a main screen.

#### Scenario: UP click
- **WHEN** UP_CLICK occurs, riding-mode selection is not active, no manual startup assist is active and no alternate-field state intercepts it
- **THEN** `ui8_assist_level` increases by 1, clamped at `ui8_number_of_assist_levels`

#### Scenario: DOWN click
- **WHEN** DOWN_CLICK occurs and walk assist is not active
- **THEN** `ui8_assist_level` decreases by 1, minimum 0

- Both set `m_assist_level_change_timeout` to 20; this timer has a visible effect only on SW102.

_Source: `firmware/common/src/mainscreen.c:657-713` `mainScreenOnPress()`_

### Requirement: Wheel speed display
The display SHALL show the wheel speed as a large integer part, a white decimal dot and a one-digit decimal part.

#### Scenario: Speed digits
- **WHEN** `wheel_speed()` runs
- **THEN** integer = `ui16_wheel_speed_x10 / 10` (HUGE_NUMBERS 61x99, x=132, y=56, width 123, right-aligned) and decimal = `% 10` (BIG_NUMBERS, x=266, y=78, width 45, centered)
- **AND** a 7x7 white square at (257..263, 129..135) is redrawn on every update as the decimal dot
- **AND** the speed received from the motor is capped at 999 (99.9) in the PERIODIC decode

#### Scenario: Imperial units
- **WHEN** `ui8_units_type != 0`
- **THEN** the unit label reads `MPH`, and the integer and decimal fields (units `kph`) are each converted at render time with `(n*100)/161`
- **Quirk [Likely]:** because the two digits are converted separately, the decimal digit is scaled 0..9 → 0..5 independently of the integer part (e.g. 25.6 km/h would render as 15.3 instead of 15.9); not run on hardware

_Source: `firmware/common/src/mainscreen.c:759-788` `wheel_speed()`; `firmware/860C_850C/src/mainscreen-850.c:90-94, 167-192`; `firmware/common/src/screen.c:601-635` `getEditableNumber()`; `firmware/common/src/state.c:1426-1431`_

### Requirement: Battery icon
The display SHALL draw a battery icon at the top left whose bars show the state of charge in steps of 10 percent.

#### Scenario: Bars and colors
- **WHEN** `ui8_g_battery_soc` changes (`battery_display()` marks the field dirty) or the screen is redrawn
- **THEN** the outline is redrawn (origin (8,0), bar 7x24 px, 1 px contour, nine full bars plus a small tip bar) and `ui8_g_battery_soc / 10` bars are filled

| Bars | Color |
|---|---|
| 4..10 | `C_GREEN` |
| 3 | `C_YELLOW` |
| 2 | `C_ORANGE` |
| 1 | `C_RED` |
| 0 (SOC 0..9) | no bar drawn |

- SOC 100 draws 10 bars (including the tip bar); SOC 90..99 draws 9.
- **Quirk:** with 0 bars the color variable is uninitialized but unused. `BATTERY_SOC_START_Y` in `lcd.c` is an unused duplicate.

_Source: `firmware/860C_850C/src/battery_gui.c:13-161` `renderBattery()`; `firmware/860C_850C/src/mainscreen-850.c:490-497` `battery_display()`_

### Requirement: Battery state of charge calculation
The display SHALL derive the displayed SOC from used watt-hours relative to the configured 100 percent capacity.

#### Scenario: SOC from Wh
- **WHEN** `rt_calc_battery_soc()` runs (every 100 ms)
- **THEN** `ui8_g_battery_soc = 100 - min(100, wh_x10 * 100 / wh_x10_100_percent)` (0 if the capacity is 0, which yields SOC 100)

#### Scenario: Automatic reset from voltage
- **WHEN** 12 s have passed (`ui8_waiting_voltage_ready_counter` = 120 ticks reached 0) and the SOC calculation mode is auto or volts
- **THEN** the battery-SOC reset flag may be set from a voltage-based lookup table (`ui8_battery_soc_used[]`); details of the modes are in `config-menus`

_Source: `firmware/common/src/state.c:911-948` `rt_calc_battery_soc()`; `firmware/common/src/mainscreen.c:38,47-52`_

### Requirement: Battery text field next to the icon
The display SHALL show one of four battery values beside the battery icon, selected per main screen.

#### Scenario: Value selection
- **WHEN** `battery_soc()` runs
- **THEN** `socField` (x=110, y=2, REGULAR font) shows, by `ui8_battery_soc_enable_array[g_showNextScreenIndex]`

| Value | Text |
|---|---|
| 0 (and any other) | empty |
| 1 | `"%3d%%"` of `ui8_g_battery_soc` |
| 2 | `"%u.%1uV"` of `ui16_battery_voltage_soc_x10` |
| 3 | remaining distance: km (`"%3u%k%m"`) when `ui8_units_type == 0`, else miles (`dist*100/161`, suffix `i`) |

- Defaults per screen 1/2/3: 1 (SOC), 3 (distance), 2 (volts).

_Source: `firmware/common/src/mainscreen.c:1462-1491` `battery_soc()`; `firmware/common/include/eeprom.h:286-288`; `firmware/860C_850C/src/mainscreen-850.c:109-129` `BATTERY_BAR`_

### Requirement: Clock and top-right field
The display SHALL show a clock or battery value at the top right of every main screen.

#### Scenario: Time field modes
- **WHEN** `time()` runs
- **THEN** `timeField` (x=234, y=2, REGULAR font) shows by `ui8_time_field_enable`: 0 empty, 1 clock as `"%d:%02d"` (default), 2 SOC `"%3d%%"`, 3 voltage `"%u.%1uV"`

#### Scenario: 12-hour clock
- **WHEN** mode 1 is active and `ui8_units_type != 0` (miles)
- **THEN** hours above 12 have 12 subtracted (13→1, 12 stays 12, 0 stays 0)

- The 24/12-hour choice follows the distance unit, not a separate setting (code comment: FIXME).

_Source: `firmware/common/src/mainscreen.c:1494-1528` `time()`; `firmware/860C_850C/src/mainscreen-850.c:499-513` `clock_time()`; `firmware/common/include/eeprom.h:289`_

### Requirement: Status bar placement
The display SHALL reserve the bottom line of every main screen for a single status message.

#### Scenario: Status bar layout
- **WHEN** a main screen is drawn
- **THEN** `warnField` is drawn at x=4, y=`SCREEN_HEIGHT`-18 = 462 in the SMALL font (10x16), max text length `MAX_FIELD_LEN` = 32 characters
- **AND** the text color follows `ColorOp`: normal = white, warning = yellow, error = red and blinking

- Only one message is shown at a time (see "Status-bar message priority").

_Source: `firmware/860C_850C/src/mainscreen-850.c:101-107` `STATUS_BAR`; `firmware/common/src/mainscreen.c:1194-1207` `renderWarning()`, `setWarning()`; `firmware/common/include/screen.h:99-107`_

### Requirement: Status-bar message priority
The display SHALL evaluate status messages in a fixed priority order and show only the first that applies.

#### Scenario: Order in warnings()
- **WHEN** `warnings()` runs every 100 ms
- **THEN** the first matching entry is shown

| Prio | Message (exact text) | Color | Condition |
|---|---|---|---|
| 1 | `Error set config` | red blinking | state `MOTOR_INIT_ERROR_SET_CONFIGURATIONS` |
| 1 | `Motor init` | yellow | state `WAIT_CONFIGURATIONS_OK` or `WAIT_GOT_CONFIGURATIONS_OK` |
| 2 | riding-mode text | normal | riding-mode selection active, or first ~6 s |
| 3 | `Service A <type>` / `Service B <type>` | yellow | first ~12 s, service distance reached |
| 4 | `e: <n> <text>` | red blinking | motor error bits |
| 5 | `Temp Shutdown` | red blinking | temperature error timer |
| 6 | `Report Bug!` | red | **Not active:** see separate requirement |
| 7 | `Temp Warning`, `Low efficiency`, `Voltage cut-off`, `Speed limit` (in that order) | yellow | timers |
| 8 | `BRAKE`, `STARTUP`, `WALK`/`CRUISE`, `LIGHT` (in that order) | normal | live flags |
| 9 | empty string | normal | nothing applies |

- **Quirk:** priority 2 hides every message below it (including motor errors) while it is active.

_Source: `firmware/common/src/mainscreen.c:1216-1460` `warnings()`_

### Requirement: Motor initialization messages in the status bar
The display SHALL show the motor initialization state in the status bar on the main screens when the motor handshake is running or failed.

#### Scenario: Handshake running
- **WHEN** state is `MOTOR_INIT_WAIT_CONFIGURATIONS_OK` or `WAIT_GOT_CONFIGURATIONS_OK` (for example after leaving the configuration screen)
- **THEN** `Motor init` is shown in yellow and `warnings()` returns early (its timers and counters do not advance)

#### Scenario: Handshake failed
- **WHEN** state is `MOTOR_INIT_ERROR_SET_CONFIGURATIONS`
- **THEN** `Error set config` is shown in red blinking and `warnings()` returns early

_Source: `firmware/common/src/mainscreen.c:1219-1229` `warnings()`_

### Requirement: Riding-mode banner
The display SHALL show the riding-mode name in the status bar for the first ~6 seconds and during riding-mode selection.

#### Scenario: Banner texts
- **WHEN** `ui8_set_riding_mode && ui8_assist_level == 0`, or `ui8_waiting_display_ready_counter != 0` (starts at 60, decremented every 100 ms tick of `warnings()`)
- **THEN** the text is `POWER ASSIST` (mode 1), `TORQUE ASSIST` (2), `CADENCE ASSIST` (3), `eMTB ASSIST` (4) or `HYBRID ASSIST` (5) in normal color; other mode values leave the previous text

- **Quirk:** `warnings()` decrements the counter in every motor-init state except the three early-return states, so it also counts down while the boot screen waits for the motor; a slow boot can consume the 6 s before any main screen is visible.

_Source: `firmware/common/src/mainscreen.c:37, 1306-1319` `warnings()`_

### Requirement: Service distance warnings
The display SHALL show a yellow service reminder during the first ~12 seconds after power-up when a service distance has run down to zero.

#### Scenario: Service A or B
- **WHEN** `ui8_waiting_voltage_ready_counter != 0` (starts at 120 ticks), the service-A (else B) enable value is non-zero and the remaining service distance is 0
- **THEN** the status bar shows `Service A ` (or `Service B `) followed by `serviceMode[enable]` from the table `{"0","chain","brakes","shocks"," "}`

- **Quirk:** enable values above 4 would index beyond the table; whether the configuration limits this was not verified (**[UNVERIFIED]**).

_Source: `firmware/common/src/mainscreen.c:1211, 1321-1339` `warnings()`_

### Requirement: Motor error codes and messages
The display SHALL translate the motor error bits into a numbered message, checking bits from lowest to highest.

#### Scenario: Bit to message
- **WHEN** `ui_vars.ui8_error_states` is non-zero
- **THEN** the first set bit in the table selects the index and text

| Bit value | Index | Text |
|---|---|---|
| 1 | 1 (`ERROR_NOT_INIT`) | `Motor not init` |
| 2 | 2 (`ERROR_TORQUE_SENSOR`) | `Torque Fault` |
| 4 | 3 (`ERROR_CADENCE_SENSOR`) | `Cadence Fault` |
| 8 | 4 (`ERROR_MOTOR_BLOCKED`) | `Motor Blocked` |
| 16 | 5 (`ERROR_THROTTLE`) | `Throttle Fault` |
| 32 | 9 (`ERROR_UNDERVOLTAGE`) if `ui8_voltage_shutdown_flag`, else 6 (`ERROR_FATAL`) | `Undervoltage` / `Fatal Error` |
| 64 | 7 (`ERROR_BATTERY_OVERCURRENT`) | `Overcurrent` |
| 128 | 8 (`ERROR_SPEED_SENSOR`) | `Speed Fault` |

- Only the lowest set bit is displayed; higher bits set at the same time are not shown.

_Source: `firmware/common/src/mainscreen.c:1210, 1341-1360` `warnings()`; `firmware/common/include/mainscreen.h:7-15`_

### Requirement: Motor error message format and blinking
The display SHALL show motor errors as `e: <index> <text>` in red blinking for as long as any error bit is set.

#### Scenario: Display
- **WHEN** an error bit is set
- **THEN** the status bar shows e.g. `e: 2 Torque Fault` in `ColorError` (red, 300 ms on/off) and no hold time applies: the message disappears as soon as the bits clear

- The bit source is PERIODIC payload byte 19 (`ui8_error_states`); the frame layout is in `display-motor-uart-protocol`.

_Source: `firmware/common/src/mainscreen.c:1361-1363, 1201-1207`; `firmware/common/src/state.c` `communications()` PERIODIC decode_

### Requirement: Motor error history
The display SHALL record motor errors and their time when the error pattern changes.

#### Scenario: Logging
- **WHEN** `ui8_error_states` differs from `ui8_last_error_states` (which is updated only when non-zero)
- **THEN** `ui32_last_errors` is shifted left 8 bits with the new index OR-ed in, and `ui32_last_error_time[3..1]` shift up with slot 0 = `ui32_RTC_total_seconds`
- **AND** `update_last_errors()` (run when entering configuration) unpacks four indexes and the elapsed days/hours for display in the configuration menus; `history_errors_reset()` clears the history on request

- **Quirk:** an error that clears and later recurs with the identical bit pattern is not logged again, because `ui8_last_error_states` is not reset to 0.

_Source: `firmware/common/src/mainscreen.c:1364-1376, 2223-2270` `warnings()`, `update_last_errors()`, `history_errors_reset()`_

### Requirement: Assist with error
The display SHALL continue to evaluate lower-priority messages when assist-with-error is enabled and the error is a torque, cadence or speed sensor fault.

#### Scenario: Assist with error enabled
- **WHEN** `ui8_assist_with_error_enabled` is set and the current index is `ERROR_TORQUE_SENSOR`, `ERROR_CADENCE_SENSOR` or `ERROR_SPEED_SENSOR`
- **THEN** the error message is set but `warnings()` continues with temperature, efficiency, cut-off, speed-limit and low-priority checks; a later match replaces the error text

#### Scenario: Otherwise
- **WHEN** the option is off or the error is another index
- **THEN** `warnings()` returns right after setting the error message

- **Quirk:** when nothing later matches, the empty-text assignment is skipped (`ui8_assist_whit_error_flag`), so the error text stays until the error bits clear.

_Source: `firmware/common/src/mainscreen.c:1377-1386, 1456-1459` `warnings()`_

### Requirement: Temperature shutdown and warning
The display SHALL show a red blinking `Temp Shutdown` and a yellow `Temp Warning` based on motor temperature or the brake input configured as temperature.

#### Scenario: Temp Shutdown
- **WHEN** (`optional_ADC_function == TEMPERATURE_CONTROL` and motor temperature >= `temperature_max_limit_value`) or (`braking` and `brake_input == TEMPERATURE`)
- **THEN** `Temp Shutdown` is shown and held for `WARNING_MESSAGE_MIN_TIME` = 30 ticks (3 s) after the condition clears

#### Scenario: Temp Warning
- **WHEN** `optional_ADC_function == TEMPERATURE_CONTROL` and motor temperature >= `temperature_min_limit_value`
- **THEN** `Temp Warning` (yellow) is shown, held 3 s after the condition clears (lower priority than `Temp Shutdown`)

- Defaults: min limit 65 °C, max limit 85 °C. `BRAKE` = 0 and `TEMPERATURE` = 1 are the `ui8_brake_input` values.

_Source: `firmware/common/src/mainscreen.c:1247-1283, 1387-1391, 1401-1405` `warnings()`; `firmware/common/include/eeprom.h:391-392`_

### Requirement: Low efficiency warning
The display SHALL show a yellow `Low efficiency` message when motor efficiency stays below the warning threshold for 12 seconds.

#### Scenario: Trigger
- **WHEN** efficiency thresholds are not DISABLED, `ui8_motor_efficiency` < the efficiency warn threshold, battery power filtered > 50 W and motor speed ERPS > 0, continuously for `LOW_EFFICIENCY_MIN_TIME` = 120 ticks (12 s)
- **THEN** `Low efficiency` is shown, held 3 s after the condition clears

- Warn threshold: 68 when mode is AUTO (default), the user value when MANUAL (default 68), 99 when DISABLED.

_Source: `firmware/common/src/mainscreen.c:1285-1304, 942-957` `warnings()`, `thresholds()`; `firmware/common/include/eeprom.h:458-460`_

### Requirement: Voltage cut-off and speed limit warnings
The display SHALL show yellow `Voltage cut-off` and `Speed limit` messages while the motor reports the corresponding flags, held 3 s after they clear.

#### Scenario: Flags
- **WHEN** PERIODIC status byte 8 bit 5 (`ui8_voltage_cut_off_flag`) or bit 4 (`ui8_speed_limit_high_flag`) is set
- **THEN** `Voltage cut-off` or `Speed limit` is shown for at least `WARNING_MESSAGE_MIN_TIME` = 3 s (cut-off has priority over speed limit)

_Source: `firmware/common/src/mainscreen.c:1231-1245, 1408-1416` `warnings()`; `firmware/common/src/state.c:1433-1438`_

### Requirement: Low-priority status texts
The display SHALL show BRAKE, STARTUP, WALK, CRUISE and LIGHT indicators in normal color in the status bar when no higher-priority message applies.

#### Scenario: Conditions
- **WHEN** no higher message is active
- **THEN** the first true case wins

| Text | Condition |
|---|---|
| `BRAKE` | `ui8_braking` and `brake_input == BRAKE` |
| `STARTUP` | startup-assist feature not DISABLED, `ui8_startup_assist`, assist level != 0 |
| `WALK` | `ui8_walk_assist`, assist level != 0, walk feature enabled and `ui8_walk_assist_state` |
| `CRUISE` | as WALK but cruise feature enabled and `ui8_cruise_state` |
| (empty) | walk flag active but neither WALK nor CRUISE applies |
| `LIGHT` | `ui8_lights` |

- The lights indicator text is `LIGHT` (the changelog calls it "LIGHTS").
- Walk assist is started by DOWN long press if walk or cruise is enabled and ends 0.4 s after DOWN is released; cruise state is set when speed >= 9.0 km/h (`CRUISE_THRESHOLD_SPEED_X10` = 90).

_Source: `firmware/common/src/mainscreen.c:1418-1459` `warnings()`; `1530-1542` `walk_assist_state()`; `firmware/common/src/state.c:241-258`_

### Requirement: Report Bug message
The display SHALL NOT show the `Report Bug!` message on the 860C because its trigger can never become true.

#### Scenario: Watchdog failure flag
- **WHEN** `wd_failure_detected` would be true
- **THEN** `warnings()` would show `Report Bug!` in red
- **AND** **Not active:** the variable is declared and read in `mainscreen.c` but never assigned anywhere, and no watchdog is implemented

_Source: `firmware/common/src/mainscreen.c:129, 1393-1398` `wd_failure_detected`_

### Requirement: Communication loss handling
The display SHALL NOT detect or report loss of communication with the motor after the boot handshake completed.

#### Scenario: Motor stops answering after READY
- **WHEN** the motor stops sending PERIODIC frames while state is `MOTOR_INIT_READY`
- **THEN** the display keeps the last received values, shows no warning and does not leave the current screen; it keeps sending a PERIODIC frame every 100 ms

#### Scenario: Comm loss before READY
- **WHEN** communication is missing during boot
- **THEN** only the boot-screen errors apply (`Error brakes or comms`, `Error RX line`, `Error set config`)

- **Not active:** `FAULT_LOSTRX` (6) and `FAULT_MISSEDTICK` (5) are defined and handled in `fault.c` but no code raises them.
- **[UNVERIFIED]** whether the motor-side error bits (e.g. byte 19) would surface a motor-side comm problem; that is motor firmware behavior.

_Source: `firmware/common/src/state.c:1377-1558` `communications()`; `firmware/common/src/fault.c:98-106`; `firmware/common/include/fault.h`_

### Requirement: Low battery handling
The display SHALL signal a low battery only through the battery icon, the battery text field, `Voltage cut-off` and the `Undervoltage` motor error, and SHALL NOT show a dedicated low-battery popup.

#### Scenario: Low SOC
- **WHEN** SOC falls
- **THEN** the icon bar count and color change at 30/20/10 percent (yellow 30, orange 20, red 10..19), the SOC text updates, and nothing else is shown

#### Scenario: Motor-side cut-off
- **WHEN** the motor sets the cut-off flag or error bit 32 with the shutdown flag
- **THEN** the status bar shows `Voltage cut-off` (yellow) or `e: 9 Undervoltage` (red blinking)

- The display does not cut power itself on low voltage and has no low-battery power-off.

_Source: `firmware/860C_850C/src/battery_gui.c:131-149`; `firmware/common/src/mainscreen.c:1231-1245, 1348-1356`_

### Requirement: Virtual throttle alternate field
The display SHALL replace the assist level with a `throttle` field on the ON/OFF+UP long press when virtual throttle is available.

#### Scenario: Start
- **WHEN** `SCREENCLICK_ALTERNATE_FIELD_START` (`ONOFFUP_LONG_CLICK`) occurs in alternate state 0
- **THEN** state goes 0 -> 1; `alternatField()` hides the assist level field, blanks 6 spaces at (15,46) (the `ASSIST` label), and goes to state 6 if (`ui8_throttle_feature_enabled` != DISABLED and street mode off) or `ui8_street_mode_throttle_enabled` != DISABLED, otherwise to state 4
- **AND** state 6 shows `fieldAlternate` (x=2, y=76, MEDIUM_NUMBERS, label `throttle`, value `ui8_throttle_virtual`) and goes to state 7; state 4 hides it and state 5 restores the assist level and returns to state 0
- **AND** the max-power alternate field (states 2-3) is **Not active** (commented out)

#### Scenario: Use and stop
- **WHEN** the field is shown (state 7) and UP_LONG_CLICK arms increments, then UP/DOWN clicks occur at assist level != 0
- **THEN** `ui8_throttle_virtual` changes by `ui8_throttle_virtual_step`, limited to 0..100
- **AND** `ONOFF_LONG_CLICK` (`SCREENCLICK_ALTERNATE_FIELD_STOP`) zeroes the value and leaves the field (state 7 -> 4 -> 5 -> 0)
- **AND** 1 s (counter 50 x 20 ms) without UP/DOWN activity zeroes the value and disarms increments but does not leave the field

#### Scenario: Start repeated in state 7
- **WHEN** `ONOFFUP_LONG_CLICK` occurs again in state 7
- **THEN** state goes 7 -> 1 -> 6 -> 7, so with the throttle condition still true the field stays shown
- **AND** **Quirk:** only a changed throttle condition (state 1 -> 4 -> 5 -> 0) leaves the field this way; a second START does not toggle it off

_Source: `firmware/common/src/mainscreen.c:497-635` `onPressAlternateField()`; `790-855` `alternatField()`; `1756-1766` `handle_buttons()`_

### Requirement: Lights indicator and toggle
The display SHALL toggle the lights state with the UP long press, show `LIGHT` in the status bar and switch the backlight brightness.

#### Scenario: Toggle
- **WHEN** UP_LONG_CLICK occurs, startup-assist lights restore is not pending and `ui8_lights_enabled` is set
- **THEN** `ui8_lights` is inverted and `set_lcd_backlight()` is called

- The same event may start manual startup assist (`ui8_startup_assist_man_delay_flag`) when the feature is not DISABLED; with lights enabled and UP still held after 2 s (`ui8_startup_assist_man_delay_counter == 20`), manual startup assist starts and the lights state is toggled back (restored).

_Source: `firmware/common/src/mainscreen.c:466-495` `anyscreen_onpress()`; `1544-1688` `startup_assist_state()`_

### Requirement: Street mode toggle and indicator
The display SHALL toggle street mode with the ON/OFF+DOWN long press when the function and its hotkey are enabled.

#### Scenario: Hotkey
- **WHEN** `SCREENCLICK_STREET_MODE` (`ONOFFDOWN_LONG_CLICK`) occurs
- **THEN** if `ui8_street_mode_function_enabled` and `ui8_street_mode_hotkey_enabled` are set, `ui8_street_mode_enabled` toggles (ui and rt copies) and the static mask is redrawn (`ASSIST` label color changes); the event is consumed either way

- There is no dedicated street-mode text; the only on-screen indicator is the `ASSIST` label color (see "ASSIST label and street-mode color").

_Source: `firmware/common/src/mainscreen.c:636-655` `onPressStreetMode()`_

### Requirement: Manual power-off
The display SHALL power itself off on an ON/OFF long press.

#### Scenario: Long press
- **WHEN** `ONOFF_LONG_CLICK` occurs and is not consumed by the alternate field, editable, scrollable or customizing handlers
- **THEN** `lcd_power_off(1)` is called (on any main screen and the configuration screen)

- The handler has no motor-init-state condition, so a long press also powers off from the boot screen (including while it waits for the motor or shows a boot error), but only after the ON/OFF button has been released once (see "Buttons ignored until first ON/OFF release").

_Source: `firmware/common/src/mainscreen.c:1705-1713` `appwide_onpress()`_

### Requirement: Automatic power-off
The display SHALL power itself off after a configurable idle time.

#### Scenario: Idle timeout
- **WHEN** `ui8_lcd_power_off_time_minutes != 0` (default 30) and wheel speed is 0, battery current is 0, not braking and no button events are active
- **THEN** a counter advances every 100 ms and at `minutes * 10 * 60` ticks `lcd_power_off(1)` is called

#### Scenario: Reset
- **WHEN** wheel speed > 0, battery current > 0, braking or any button event occurs, or the option is 0
- **THEN** the counter is reset to 0

- The counter runs independently of the motor-init state, so it also applies while the boot screen waits.

_Source: `firmware/common/src/state.c:1352-1373` `automatic_power_off_management()`; `firmware/common/include/eeprom.h:398`_

### Requirement: Power-off sequence
The display SHALL save its state, blank the LCD, drop its backlight to minimum and cut system power when powering off.

#### Scenario: lcd_power_off()
- **WHEN** `lcd_power_off()` runs
- **THEN** `ui32_wh_x10_offset` = `ui32_wh_x10`, `eeprom_write_variables()` runs, the screen is filled black, `lcd_set_backlight_intensity(0)` is called (clamped to 5 percent, never fully off), `system_power(0)` is called and the CPU spins in `while(1)`

- No goodbye screen is shown. Hardware effect of `system_power(0)` while the ON/OFF button is still pressed is **[UNVERIFIED]**. The `updateDistanceOdo` argument is unused.

_Source: `firmware/860C_850C/src/lcd.c:72-109`; `firmware/860C_850C/src/pins.c:75-90`_

### Requirement: Dead power-off helper
The display SHALL NOT use `power_off_management()`.

#### Scenario: Unused function
- **WHEN** the firmware runs
- **THEN** `power_off_management()` (ON/OFF long click with UP and DOWN released on `LCD_SCREEN_MAIN`) is never called
- **AND** **Not active:** it is dead code in `lcd.c`

_Source: `firmware/860C_850C/src/lcd.c:59-68` `power_off_management()`_

### Requirement: Backlight brightness by lights state
The display SHALL use one configured brightness while the lights are on and another while they are off.

#### Scenario: set_lcd_backlight()
- **WHEN** `set_lcd_backlight()` is called (boot, lights toggle, light-sensor change, configuration callbacks)
- **THEN** the PWM duty is set from `ui8_lcd_backlight_on_brightness` when `ui8_lights` is 1, else `ui8_lcd_backlight_off_brightness`
- **AND** the defaults on non-SW102 builds are on = 20 and off = 80

- **Quirk:** with defaults the backlight is dimmer with lights on (20) than with lights off (80).
- Value to duty: `lcd_set_backlight_intensity(x)`: x/5, clamped 1..20, compare = n x 2000 on TIM3 (100 Hz, period 40000), i.e. 5 to 100 percent in 5 percent steps.

_Source: `firmware/common/src/state.c:87-92` `set_lcd_backlight()`; `firmware/860C_850C/src/lcd.c:72-87`; `firmware/common/include/eeprom.h:397-406`; `firmware/860C_850C/src/mainscreen-850.c:532-542`_

### Requirement: Automatic lights from light sensor
The display SHALL optionally switch the lights state, and with it the backlight, from the built-in light sensor on 860C variants.

#### Scenario: Sensor enabled
- **WHEN** `ui8_light_sensor_enabled` is set (default 0, 860C builds only)
- **THEN** threshold = `sensitivity * 30 + 1100` (default sensitivity 60); if ADC >= threshold - (hysteresis << 5) (default hysteresis 10) then `ui8_lights = 1` (dark); otherwise after 100 consecutive ticks (10.0 s) `ui8_lights = 0`; `set_lcd_backlight()` follows every tick

- **Quirk [Likely]:** the second branch condition (`threshold + hyst >= ADC`) is always true when the first is false, so only the lower hysteresis bound has an effect.
- The sensor is not built on 850C variants.

_Source: `firmware/common/src/mainscreen.c:2189-2221` `auto_on_off_lights()`; `firmware/common/include/eeprom.h:408-412`_

### Requirement: Fault screen
The display SHALL show a full-screen fault page and halt on an assert or hard fault.

#### Scenario: Fault raised
- **WHEN** `app_error_fault_handler(id, pc, info)` is called (from `HardFault_Handler`, `assert_failed` or `__assert_func`)
- **THEN** it shows `FAULT` (inverted title), the id as `0x%lx`, a `PC` heading with `0x%06lx`, and an `Info` heading with id-dependent text, via `panicScreenShow(&faultScreen)`

| id | Info text |
|---|---|
| `FAULT_GCC_ASSERT` (10), `FAULT_SOFTDEVICE` (1) | `file:line (err)` (`nofile` if NULL) |
| `FAULT_HARDFAULT` (2) | none on STM32 (PC only) |
| `FAULT_MISSEDTICK` (5) | `missed tick` |
| `FAULT_STACKOVERFLOW` (4) | `stack overflow` |
| `FAULT_LOSTRX` (6) | `lost rx` |
| other | `%08lx` of info |

- After drawing, the handler clears button events and loops forever calling `buttons_clock()`; on non-SW102 the ON/OFF branch is an empty statement (`// FIXME`), so there is no reboot or power-off, and the display must be power cycled.
- Only `FAULT_HARDFAULT` (via `HardFault_HandlerC`, id 2, pc = stacked PC) and `FAULT_GCC_ASSERT` (via `assert_failed`, `__assert_func`; STM32 `USE_FULL_ASSERT` is enabled) are raised in the 860C build. `FAULT_NRFASSERT` (3) and `FAULT_TSDZ2_WRONG_FIRMWARE` (7) are defined but unused.

_Source: `firmware/common/src/fault.c:30-150` `faultScreen`, `app_error_fault_handler()`; `firmware/860C_850C/src/fault.c:11-77`; `firmware/common/include/fault.h`_

### Requirement: 850C and SW102 differences
The display SHALL differ between the 860C and 850C builds only in the points listed here, and SW102 behavior is out of scope.

#### Scenario: 850C vs 860C
- **WHEN** the build is `DISPLAY_850C` or `DISPLAY_850C_2021`
- **THEN** the boot label reads `850C firmware version:`, simulation mode is available (`SIMULATING TSDZ2!` when battery < 14.0 V), there is no M button or `auto_on_off_lights()`, `SCREENCLICK_START_EDIT` = `ONOFF_CLICK`, `SCREENCLICK_EXIT_SCROLLABLE` = `ONOFF_LONG_CLICK`, `SCREENCLICK_START_CUSTOMIZING` = `UPDOWN_LONG_CLICK`, `SCREENCLICK_STOP_CUSTOMIZING` = `ONOFF_LONG_CLICK`; the main screens, battery icon and status bar are shared code
- **AND** on the 860C the mapping is `SCREENCLICK_START_EDIT`/`STOP_EDIT` = `M_CLICK`, `EXIT_SCROLLABLE` = `ONOFF_CLICK`, `START_CUSTOMIZING`/`STOP_CUSTOMIZING` = `M_LONG_CLICK`

#### Scenario: SW102
- **WHEN** the build is `SW102`
- **THEN** it uses abbreviated texts (e.g. `Mot no ini`, `e: config`, `Temp Shut`), a 64x128 screen, and shows the assist level in the speed field for 5 s after boot and 2 s after each UP/DOWN click (`m_assist_level_change_timeout`); none of this applies to the 860C

_Source: `firmware/common/include/screen.h:589-617`; `firmware/common/src/mainscreen.c:345-358, 1210-1213` `_S()` string pairs; `firmware/common/src/state.c:1606-1627`_

## Known gaps and uncertainties
- **Pixel layout at runtime.** Coordinates are taken from layout tables; negative `y` values on the boot screen (-20, -6, -8) and the `width = -5`/`-1`/`0` conventions were not traced through `renderLayouts`. **[UNVERIFIED]**
- **Screen index persistence.** The first-screen-after-boot analysis (default shows `mainScreen2`; after a configuration visit the next boot shows the following screen) is derived from reading `showNextScreen()` and `eeprom.c` only; it was not run on hardware. **[UNVERIFIED]**
- **Imperial speed digits.** The separate conversion of integer and decimal speed digits (requirement "Wheel speed display") follows from `getEditableNumber()` applying to both read-only fields; not observed on a display. **[UNVERIFIED]**
- **Unused motor-init states.** `MOTOR_INIT_RECEIVED_MOTOR_FIRMWARE_VERSION` (6) and `MOTOR_INIT_ERROR` (12) appear unused; only `state.c` and `mainscreen.c` were searched.
- **Error bits during init.** The firmware-version frame writes payload byte 3 into `rt_vars.ui8_error_states`; meaning and display effect of that byte before the first PERIODIC frame are motor-firmware behavior. **[UNVERIFIED]**
- **Service table range.** `serviceMode[]` has 5 entries; the allowed range of the enable value is not verified here (see `config-menus`).
- **Brake/temperature input.** Behavior of `brake_input == TEMPERATURE` hardware wiring is not verified; only the display-side logic is documented.
- **Power-off hardware.** Whether `system_power(0)` cuts power while the ON/OFF button is still pressed, and the real backlight at 5 percent after blanking, are hardware behaviors not verifiable from code.
- **Changelog vs code.** `changelog_860C.txt` lists `e 6 Fatal error` and `LIGHTS`; the code shows `e: 6 Fatal Error` and `LIGHT`. Code was specified.
- **Forum sources.** The Endless Sphere thread by mbrusa was not consulted; no `[FORUM-ONLY]` statements are included.
- **Scope left out.** Configuration menu items, the customizable-field catalogue and graphs, button debounce/timing and UART frame layouts are covered by `config-menus`, `configurable-fields`, `buttons-hotkeys` and `display-motor-uart-protocol`.
