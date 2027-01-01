# Buttons and Hotkeys Specification

## Purpose
Baseline of the AS-BUILT user-input behavior of the 860C display firmware (TSDZ2 OSF, STM32F103, build macros `DISPLAY_860C`, `DISPLAY_860C_V12`, `DISPLAY_860C_V13`): physical buttons, sampling, the button event model and its timings, key-to-action mapping per context, the street-mode hotkey and other fixed key combinations, and power-off/auto power-off. It documents what the code does today, including quirks and compiled-out code; it does not describe desired behavior. Screens are in `screens-navigation`, menu items in `config-menus`, customizable fields in `configurable-fields`, UART frames in `display-motor-uart-protocol`. SW102 is out of scope.

## Requirements

### Requirement: Four physical buttons with variant-specific pins
The display SHALL read four push buttons (ON/OFF, UP, DOWN, M) from fixed GPIO pins that depend on the hardware variant macro selected at build time.

#### Scenario: Pin map per build variant
- **WHEN** the firmware is built for `DISPLAY_860C`, `DISPLAY_860C_V12` / `DISPLAY_860C_V13`, or (for comparison) `DISPLAY_850C` / `DISPLAY_850C_2021`
- **THEN** the buttons are read from these pins

| Button | `DISPLAY_860C` | `DISPLAY_860C_V12`, `_V13` | `DISPLAY_850C`, `_2021` |
|---|---|---|---|
| ON/OFF | PC12 | PC12 | PC12 |
| UP | PC11 | PC1 | PC11 |
| DOWN | PA15 | PC0 | PA15 |
| M | PC2 | PC2 | none: `buttons_get_m_state()` always returns 0 |

_Source: `firmware/860C_850C/src/pins.h` lines 50-77 (`BUTTON_*__PORT/PIN`); `firmware/common/src/buttons.c` `buttons_get_m_state()` lines 63-69_

### Requirement: Buttons are active-low floating inputs
The display SHALL configure every button pin as a floating input and report a button as pressed when the pin reads 0.

#### Scenario: GPIO configuration and polarity
- **WHEN** `pins_init()` runs at boot
- **THEN** ON/OFF, UP, DOWN and (860C variants) M are set to `GPIO_Mode_IN_FLOATING` at `GPIO_Speed_2MHz`
- **AND** each `buttons_get_*_state()` returns 1 (pressed) when `GPIO_ReadInputDataBit(...) == 0` and 0 otherwise
- **AND** no internal pull-up or pull-down is configured by firmware (external pull-ups are assumed) **[UNVERIFIED]** (hardware schematic not in repository)

_Source: `firmware/860C_850C/src/pins.c` `pins_init()` lines 42-62; `firmware/common/src/buttons.c` lines 33-69_

### Requirement: UP and DOWN can be swapped by configuration
The display SHALL swap the roles of the UP and DOWN pins for all consumers when the "Buttons invert" setting is set to "invert".

#### Scenario: Invert setting applied inside the state getters
- **WHEN** `ui_vars.ui8_buttons_up_down_invert` is 1
- **THEN** `buttons_get_up_state()` reads the DOWN pin and `buttons_get_down_state()` reads the UP pin
- **AND** every event, walk assist, startup assist, virtual throttle and edit-mode repeat that uses these getters sees the swapped buttons

The setting is stored in `bit_data_2` bit 0 (EEPROM), default `DEFAULT_VALUE_BUTTONS_UP_DOWN_INVERT` = 0 ("default"); menu item "Buttons invert" (Display menu, values "default" / "invert"), see `config-menus`.

_Source: `firmware/common/src/buttons.c` lines 38-56; `firmware/common/src/eeprom.c` lines 556, 1005; `firmware/common/include/eeprom.h` line 415; `firmware/common/src/configscreen.c` line 350_

### Requirement: Power-hold output pins keep the display powered
The display SHALL drive its power-hold output pin(s) high at boot by calling `system_power(1)` and SHALL drive them low in `lcd_power_off()`.

#### Scenario: Power latch pins per variant
- **WHEN** `main()` runs after `pins_init()` and `adc_init()`
- **THEN** `system_power(1)` sets the hold pins and `USB_CHARGE` (PA3) high

| Variant | `SYSTEM_POWER_ON_OFF` | `SYSTEM_POWER_2_ON_OFF` |
|---|---|---|
| `DISPLAY_860C` | PA11 | not defined |
| `DISPLAY_860C_V12` | PA11 | PA12 |
| `DISPLAY_860C_V13` | PC13 | PD2 |
| `DISPLAY_850C`, `_2021` | PC1 | not defined |

- **AND** `system_power(0)` resets the same pins low
- **AND** how a hardware press of ON/OFF first powers the board before the firmware runs is not visible in code **[UNVERIFIED]** (hardware behavior)

_Source: `firmware/860C_850C/src/pins.h` lines 14-33; `firmware/860C_850C/src/pins.c` `pins_init()` lines 30-40, `system_power()` lines 75-91; `firmware/860C_850C/src/main.c` line 51_

### Requirement: Buttons are sampled once per main-loop tick of about 20 ms
The display SHALL run the button state machines once per `main_idle()` call, which the main loop starts when more than 20 ms have passed since the previous start.

#### Scenario: Effective tick period
- **WHEN** the `main()` loop compares the 1 ms SysTick counter with the last start time
- **THEN** it calls `main_idle()` only if the difference is strictly greater than 20, so the period is 21 ms or more (nominally 20 ms in the constants, `BUTTONS_CLOCK_MS` = 20)
- **AND** a tick that also runs `screen_clock()` work (every 100 ms or more) can be longer; the code comment states `main_idle()` takes about 11 ms (measured 2019) **[UNVERIFIED]** (not re-measured)

All timings below are given in ticks, as nominal ms (tick = 20 ms) and approximate ms at 21 ms per tick.

_Source: `firmware/860C_850C/src/main.c` lines 63-76; `firmware/common/src/buttons.c` lines 19-20; `firmware/860C_850C/src/timers.c` lines 25-35 (SysTick 1 ms)_

### Requirement: No dedicated debounce filter
The display SHALL NOT filter contact bounce in software beyond the fact that each button state machine reads each pin once per tick.

#### Scenario: What the "20 ms debounce" comment means
- **WHEN** `handle_buttons()` dispatches events and then calls `buttons_clock()`
- **THEN** there is no multi-sample filter; a pin level seen once per tick is used directly
- **AND** the source comment "provide a 20ms debounce" only describes the order (dispatch first, sample after), not a filter

**Quirk:** a single-tick bounce while released can start the state machine (state 0 to 1) and produce a click on the next tick. **[Likely]** (derived from the state machines; not measured on hardware).

_Source: `firmware/common/src/mainscreen.c` `handle_buttons()` lines 1744-1786 (line 1785 comment); `firmware/common/src/buttons.c` `buttons_clock()` lines 206-449_

### Requirement: Order of work inside one tick
The display SHALL process one tick in this order: auto power-off counter (every 100 ms or more), dispatch of pending button events, sampling of the button state machines, and then the 100 ms screen/state update.

#### Scenario: main_idle sequence
- **WHEN** `main_idle()` runs
- **THEN** it calls `automatic_power_off_management()` only when at least 100 ms passed since its last call
- **AND** it calls `handle_buttons()` every tick (dispatch events already in `buttons_events`, then `buttons_clock()` at the end)
- **AND** it calls `screen_clock()` after that; `screen_clock()` does its real work (`password_check()`, `copy_rt_to_ui_vars()`, `lcd_main_screen()` including `walk_assist_state()` and `startup_assist_state()`, `auto_on_off_lights()`, `alternatField()`, `screenUpdate()`) only when at least 100 ms passed since its last run
- **AND** an event set by `buttons_clock()` in tick N is therefore dispatched at the start of tick N+1

_Source: `firmware/common/src/mainscreen.c` `main_idle()` lines 1789-1802, `screen_clock()` lines 866-905, `lcd_main_screen()` lines 747-750_

### Requirement: Button events are bit flags in one global mask
The display SHALL represent button events as bit flags OR-ed into the single global `buttons_events` mask; there is no event queue and no held, repeat or release event.

#### Scenario: Event catalogue
- **WHEN** a button state machine recognises a gesture
- **THEN** it sets exactly one of these bits via `buttons_set_events()`

| Event | Value | Meaning |
|---|---|---|
| `ONOFF_CLICK` | 1 | ON/OFF short press (released) |
| `ONOFF_CLICK_LONG_CLICK` | 2 | ON/OFF released quickly, pressed again and held |
| `ONOFF_LONG_CLICK` | 4 | ON/OFF held for the long time |
| `ONOFFUP_LONG_CLICK` | 8 | UP held long while ON/OFF is down |
| `ONOFFDOWN_LONG_CLICK` | 16 | DOWN held long while ON/OFF is down |
| `UP_CLICK` | 32 | UP short press (on release) |
| `UP_LONG_CLICK` | 64 | UP held long, alone |
| `UPDOWN_LONG_CLICK` | 128 | UP or DOWN held long while the other is down |
| `DOWN_CLICK` | 256 | DOWN short press (on release) |
| `DOWN_LONG_CLICK` | 512 | DOWN held long, alone |
| `M_CLICK` | 1024 | M short press (on release) |
| `M_LONG_CLICK` | 2048 | M held long |
| `ONOFFUPDOWN_LONG_CLICK` | 4096 | ON/OFF, UP and DOWN held together |

- **AND** there is no M combination event, and a long press generates its event once, while the button is still held

_Source: `firmware/common/include/buttons.h` lines 12-27; `firmware/common/src/buttons.c` `buttons_set_events()` line 193_

### Requirement: Event timing constants
The display SHALL use 1500 ms for the long-press threshold of ON/OFF, UP, DOWN and M, 200 ms for the ON/OFF quick-click threshold and 300 ms for the ON/OFF double-click window.

#### Scenario: Constants and tick conversion
- **WHEN** the state machines compare counters with `MS_TO_TICKS(x)` = x / 20
- **THEN** the thresholds are as in this table (real time assumes 21 ms per tick)

| Constant | ms | Ticks | Used for |
|---|---|---|---|
| `TIME_1` | 1500 | 75 | long press (ON/OFF, UP, DOWN, M) |
| `TIME_2` | 200 | 10 | ON/OFF: max press length that may be the first half of a double press |
| `TIME_3` | 300 | 15 | ON/OFF: wait for the second press after a quick press |
| `TIME_4` | 1500 | 75 | ON/OFF: long press after a quick click |

_Source: `firmware/common/src/buttons.c` lines 14-20_

### Requirement: ON/OFF click and long click state machine
The display SHALL emit `ONOFF_LONG_CLICK` while ON/OFF is still held after more than 75 ticks, and SHALL emit `ONOFF_CLICK` when it is released earlier, delaying the click when the press was very short.

#### Scenario: ON/OFF press lengths
- **WHEN** ON/OFF is pressed and the state machine counts ticks from the tick that first saw it pressed
- **THEN** the results are as follows

| Press | Result |
|---|---|
| held until the counter exceeds 75 (76th tick, about 1.52 s nominal / 1.6 s real) | `ONOFF_LONG_CLICK` fires once while held; the machine then waits for release |
| released when the counter is 11 to 75 | `ONOFF_CLICK` on the release tick |
| released when the counter is 10 or less (200 ms nominal) | no event yet; the machine waits up to 16 ticks (about 0.32 s nominal / 0.34 s real) |
| no second press within those 16 ticks | `ONOFF_CLICK` |
| second press within the wait, released before 75 ticks | a single `ONOFF_CLICK` on the second release |
| second press within the wait, held more than 75 ticks | `ONOFF_CLICK_LONG_CLICK` |

- **AND** a very short tap is thus reported 0.3 s or more after release, and a double tap never produces two clicks

_Source: `firmware/common/src/buttons.c` `buttons_clock()` ON/OFF switch lines 216-297_

### Requirement: M, UP and DOWN click and long click state machines
The display SHALL emit a click for M, UP or DOWN on release when the press lasted less than the long threshold, and a long event once when the press has been held for 77 ticks.

#### Scenario: Press lengths for M, UP and DOWN
- **WHEN** one of these buttons is pressed
- **THEN** the state machine compares `counter++ > 75` each tick, so the long event fires at the 77th tick after the first sample (about 1.54 s nominal / 1.6 s real)
- **AND** a release before that tick sets `UP_CLICK`, `DOWN_CLICK` or `M_CLICK` at once (no click delay, unlike ON/OFF)
- **AND** after the long event the machine waits for release and produces no click on that release
- **AND** the long-press check runs before the release check in the same tick

_Source: `firmware/common/src/buttons.c` M lines 303-337, UP lines 343-392, DOWN lines 398-447_

### Requirement: Combination long events are generated from the UP/DOWN timers
The display SHALL generate `ONOFFUP_LONG_CLICK`, `ONOFFDOWN_LONG_CLICK`, `UPDOWN_LONG_CLICK` and `ONOFFUPDOWN_LONG_CLICK` only at the moment the UP or DOWN long timer expires, from the state of the other buttons at that instant.

#### Scenario: Selection of the long event when the UP timer expires
- **WHEN** the UP long timer expires (DOWN is symmetric, with `ONOFFDOWN_LONG_CLICK` instead of `ONOFFUP_LONG_CLICK`)
- **THEN** ON/OFF and DOWN both pressed: `buttons_clear_all_events()`, then DOWN/ON/OFF/M machines reset to state 0, then `ONOFFUPDOWN_LONG_CLICK` is set
- **AND** only ON/OFF pressed: `ONOFFUP_LONG_CLICK` (the ON/OFF machine is not reset and keeps counting)
- **AND** only DOWN pressed: `UPDOWN_LONG_CLICK`
- **AND** neither: `UP_LONG_CLICK`
- **AND** M is not part of any combination, and the UP machine goes to "wait for release"

_Source: `firmware/common/src/buttons.c` lines 352-380 (UP) and 407-436 (DOWN)_

### Requirement: Combination order restriction between ON/OFF and UP/DOWN
The display SHALL only deliver a combination with ON/OFF when UP or DOWN was sampled as pressed at least one tick before ON/OFF, because the ON/OFF long timer is shorter by one tick and runs first.

#### Scenario: Press order and resulting event
- **WHEN** ON/OFF is first sampled pressed at tick T_on and UP (or DOWN) at tick T_up, and all stay pressed
- **THEN** if T_on is less than or equal to T_up, `ONOFF_LONG_CLICK` is set at tick T_on+76, before the UP/DOWN timer at T_up+77, and the next dispatch powers the display off
- **AND** if T_on equals T_up+1, both `ONOFF_LONG_CLICK` and the combination are set in the same tick and the combination handler runs first on main screens
- **AND** if T_on is later than T_up+1, the combination is set first, provided ON/OFF is still pressed when the UP/DOWN timer expires (about 1.54 s after the UP/DOWN press)
- **AND** for the three-button combination the first of UP/DOWN to expire generates it, and ON/OFF and the other button must already be down

The arithmetic is certain from the code. Real finger timing of the operator is not measured. **[Likely]** for the user-visible conclusion "press UP/DOWN first, then ON/OFF", which matches the repository manual text ("while pressing DOWN, long-press POWER").

_Source: `firmware/common/src/buttons.c` lines 216-232 (ON/OFF before UP in the same `buttons_clock()` call), 343-380; `manuals/TSDZ2-OSF-V20.1C.5-2-860C-Display-Configuration-Guide.pdf` (secondary)_

### Requirement: Clearing all events requires a new press
The display SHALL, after `buttons_clear_all_events()`, clear the mask and all four state machines and SHALL ignore all buttons until every button has been released once.

#### Scenario: Clear then release-required
- **WHEN** `buttons_clear_all_events()` runs (a handled event, a three-button combination, boot-screen exit, or fault screen start)
- **THEN** `buttons_events` is set to 0, ON/OFF, UP, DOWN and M machines are reset to state 0 and the internal flag `ui32_m_clear_event` is set
- **AND** `buttons_clock()` returns early on every tick while any button is still pressed, and resumes only after all are released
- **AND** therefore a button that is still held after a handled event produces no further event until released and pressed again

_Source: `firmware/common/src/buttons.c` `buttons_clear_all_events()` lines 197-204, `buttons_clock()` lines 206-214_

### Requirement: Unhandled events stay pending
The display SHALL keep an event bit set in `buttons_events` until some handled event calls `buttons_clear_all_events()`; events that no handler consumes are therefore re-offered to the handlers on every tick.

#### Scenario: Unconsumed events on the 860C
- **WHEN** an event is not claimed by any handler in the current screen context
- **THEN** its bit stays set; examples: `M_CLICK` on a main screen, `UPDOWN_LONG_CLICK` on a main screen when not customizing, `ONOFF_CLICK_LONG_CLICK` everywhere, `UP_LONG_CLICK` / `DOWN_LONG_CLICK` in the configuration menu, `ONOFFUP_LONG_CLICK` and `ONOFFDOWN_LONG_CLICK` in the configuration menu, `DOWN_LONG_CLICK` on a main screen when both walk assist and cruise features are disabled, `UP_CLICK` while manual startup assist is active, and `DOWN_CLICK` while walk assist is active
- **AND** `automatic_power_off_management()` treats any non-zero `buttons_events` as "button active" and restarts its counter, so a stuck event blocks auto power-off **[Likely]**
- **AND** after `ONOFFUP_LONG_CLICK` or `ONOFFDOWN_LONG_CLICK` is left unhandled (for example in the menu) while ON/OFF stays held, the still-running ON/OFF machine can add `ONOFF_LONG_CLICK` (76 ticks after ON/OFF was first seen), which then powers the display off **[Likely]** (derived from the state machines; not observed on hardware)

_Source: `firmware/common/src/mainscreen.c` `handle_buttons()` lines 1744-1786; `firmware/common/src/state.c` `automatic_power_off_management()` lines 1352-1373; `firmware/common/src/buttons.c` lines 343-392_

### Requirement: First ON/OFF release after power-on is swallowed
The display SHALL discard all ON/OFF events that exist when ON/OFF is first seen released after boot, and SHALL dispatch no button events before that moment.

#### Scenario: Power-on press held past boot
- **WHEN** `handle_buttons()` first observes `buttons_get_onoff_state() == 0` after start
- **THEN** it clears `ONOFF_CLICK`, `ONOFF_LONG_CLICK` and `ONOFF_CLICK_LONG_CLICK` and starts dispatching events
- **AND** while the flag is still pending, `buttons_events && firstTime == 0` is false, so UP, DOWN and M events are also not dispatched
- **AND** this prevents the press that powered the display on from being read as a long press (power-off) or click

**Quirk:** ON/OFF events created after this first release (for example the delayed click of a very short power-on tap, up to 16 ticks later) are not swallowed. **[Likely]**

_Source: `firmware/common/src/mainscreen.c` `handle_buttons()` lines 1744-1754, 1768_

### Requirement: Event dispatch order
The display SHALL offer the pending events first to the current screen's handlers (`screenOnPress`) and then to the application-wide handler (`appwide_onpress`), and SHALL clear all events when either claims one.

#### Scenario: Two-level dispatch
- **WHEN** `buttons_events` is non-zero and the first-release swallow is done
- **THEN** `screenOnPress(buttons_events)` runs; if it returns false, `appwide_onpress(buttons_events)` runs
- **AND** if either returns true, `buttons_clear_all_events()` is called (so only one claimed action per dispatch, and a release is then required)
- **AND** `appwide_onpress()` thus sees an event only when no screen handler claimed it

_Source: `firmware/common/src/mainscreen.c` `handle_buttons()` lines 1768-1783, `appwide_onpress()` lines 1705-1742_

### Requirement: Handler order inside screenOnPress
The display SHALL try the edit-mode handler, then the menu handler, then the customizing handler (only at assist level 0), then the screen's own `onPress`, and stop at the first that claims the events.

#### Scenario: Handler chain
- **WHEN** `screenOnPress()` runs
- **THEN** `onPressEditable()` runs only if a field is being edited (`curActiveEditable`)
- **AND** `onPressScrollable()` runs next (it returns false when no menu is active)
- **AND** `onPressCustomizing()` runs only when `ui_vars.ui8_assist_level == 0`
- **AND** `curScreen->onPress` runs last; it is `mainScreenOnPress` for the three main screens and absent for `configScreen` and `bootScreen`

_Source: `firmware/common/src/screen.c` `screenOnPress()` lines 2153-2165; `firmware/860C_850C/src/mainscreen-850.c` lines 135, 252, 369 (`.onPress = mainScreenOnPress`)_

### Requirement: Main-screen key map on the 860C
The display SHALL map button events on the main screens to actions according to the table in this requirement.

#### Scenario: Key to action table (main screens, assist level above 0, alternate field idle)
- **WHEN** a main screen is shown and the event is claimed in the order virtual throttle, `anyscreen_onpress()`, street mode, assist keys, `appwide_onpress()`
- **THEN** the action is as follows

| Event | Condition | Action | Handler |
|---|---|---|---|
| `UP_CLICK` | startup-assist manual flag not set | assist level +1 (max `ui8_number_of_assist_levels`), or riding mode +1 (5 wraps to 1) when riding-mode select is on | `mainScreenOnPress()` |
| `DOWN_CLICK` | `ui_vars.ui8_walk_assist` is 0 | assist level -1 (min 0), or riding mode -1 (1 wraps to 5) when riding-mode select is on | `mainScreenOnPress()` |
| `UP_LONG_CLICK` | startup-assist lights-restore flag not set | toggle lights (if enabled) and/or start manual startup assist | `anyscreen_onpress()` |
| `DOWN_LONG_CLICK` | walk assist or cruise feature enabled | set `ui_vars.ui8_walk_assist = 1` | `anyscreen_onpress()` |
| `ONOFF_CLICK` | motor init state `READY` or `SIMULATING` | assist level above 0: next main screen; level 0: toggle riding-mode select | `appwide_onpress()` |
| `ONOFF_LONG_CLICK` | always (except virtual throttle active) | power off | `appwide_onpress()` |
| `ONOFFUP_LONG_CLICK` | always | enter virtual-throttle alternate field | `onPressAlternateField()` |
| `ONOFFDOWN_LONG_CLICK` | always consumed | toggle street mode if function and hotkey enabled | `onPressStreetMode()` |
| `ONOFFUPDOWN_LONG_CLICK` | always | enter configuration menu | `appwide_onpress()` |
| `M_LONG_CLICK` | assist level above 0 | enter configuration menu | `appwide_onpress()` |
| `M_LONG_CLICK` | assist level 0 | start field customizing | `onPressCustomizing()` |
| `M_CLICK`, `UPDOWN_LONG_CLICK`, `ONOFF_CLICK_LONG_CLICK` | - | no action (stay pending) | - |

_Source: `firmware/common/include/screen.h` lines 595-604 (`SCREENCLICK_*`); `firmware/common/src/mainscreen.c` `mainScreenOnPress()` lines 657-713, `anyscreen_onpress()` lines 466-495, `appwide_onpress()` lines 1705-1742_

### Requirement: Assist level keys
The display SHALL raise the assist level on UP click and lower it on DOWN click, clamped to 0 and the configured number of assist levels.

#### Scenario: Level change limits and side effects
- **WHEN** `UP_CLICK` arrives and `ui8_startup_assist_man_flag` is 0 and riding-mode select is off
- **THEN** `ui8_assist_level` is incremented and clamped to `ui8_number_of_assist_levels` (default `DEFAULT_VALUE_NUMBER_OF_ASSIST_LEVELS` = 9)
- **AND** `m_assist_level_change_timeout` is set to 20 (2 s; it is only shown on the SW102)
- **AND** `DOWN_CLICK` decrements to a minimum of 0, and is ignored while `ui_vars.ui8_walk_assist` is 1
- **AND** the event is reported as handled even when the level does not change (clamped)
- **AND** `UP_CLICK` while the startup-assist manual flag is set, and `DOWN_CLICK` while `ui8_walk_assist` is 1, are not handled by any handler and stay pending
- **AND** the assist keys act only while the alternate-field state is 0 (not during virtual throttle)

The display shows level 0 as the "off" level (motor assist off); the motor-side effect of level 0 is in `display-motor-uart-protocol`.

_Source: `firmware/common/src/mainscreen.c` lines 671-712, `firmware/common/include/eeprom.h` line 265_

### Requirement: Riding-mode selection at assist level 0
The display SHALL let the user select the riding mode with ON/OFF click and UP/DOWN click only while assist level is 0.

#### Scenario: Riding-mode select toggle
- **WHEN** `ONOFF_CLICK` arrives at assist level 0 (and motor init state is `READY` or `SIMULATING`)
- **THEN** the static flag `ui8_set_riding_mode` is toggled
- **AND** while it is set, `UP_CLICK` increments `ui8_riding_mode` (1 to 5, 5 wraps to 1) and `DOWN_CLICK` decrements it (1 wraps to 5); the assist level cannot be changed
- **AND** the mode name is shown as a warning while the flag is set and assist level is 0 (it is also shown while `ui8_waiting_display_ready_counter` is non-zero): 1 "POWER ASSIST", 2 "TORQUE ASSIST", 3 "CADENCE ASSIST", 4 "eMTB ASSIST", 5 "HYBRID ASSIST"
- **AND** an ON/OFF click at assist level above 0 clears the flag (`ui8_set_riding_mode = 0` after `showNextScreen()`)

**Quirk:** the riding-mode select flag is not cleared when the assist level is raised by other means; while it is set, `UP_CLICK` changes the riding mode instead of the assist level. It clears only by a second ON/OFF click at level 0 or an ON/OFF click at level above 0. **[Likely]** (derived from code).

_Source: `firmware/common/src/mainscreen.c` lines 34, 671-712, 1311-1320, 1718-1729_

### Requirement: Screen change with ON/OFF click
The display SHALL advance to the next main screen on ON/OFF click at assist level above 0, and SHALL do nothing with it until the motor initialization is ready.

#### Scenario: Next-screen rules
- **WHEN** `ONOFF_CLICK` reaches `appwide_onpress()`
- **THEN** it acts only if `g_motor_init_state` is `MOTOR_INIT_READY` or `MOTOR_INIT_SIMULATING`; otherwise it falls through unhandled
- **AND** `showNextScreen()` steps `g_showNextScreenIndex` through `screens[]` = { mainScreen1, mainScreen2, mainScreen3, NULL } and wraps to the first after the last
- **AND** if `ui8_configuration_flag` is set (came from the menu), the index is not advanced and the flag is cleared, so the previous main screen is shown again

_Source: `firmware/common/src/mainscreen.c` `showNextScreen()` lines 1691-1702, `appwide_onpress()` lines 1715-1729; `firmware/860C_850C/src/mainscreen-850.c` line 487_

### Requirement: Walk assist and cruise by holding DOWN
The display SHALL set the walk-assist flag when DOWN is held long and SHALL keep it while DOWN stays pressed, clearing it 0.4 s after release.

#### Scenario: Walk-assist flag lifecycle
- **WHEN** `DOWN_LONG_CLICK` arrives on a main screen and `ui8_walk_assist_feature_enabled` or `ui8_cruise_feature_enabled` is set
- **THEN** `ui_vars.ui8_walk_assist` becomes 1
- **AND** every 100 ms, `walk_assist_state()` sets `ui8_walk_assist_timeout = 4` while DOWN is pressed; after release it decrements and clears the flag when it reaches 0 (about 0.4 s)
- **AND** when both features are disabled the flag is forced to 0
- **AND** the flag is set even at assist level 0, but `state.c` forwards walk assist to the motor only when `assist_level != 0` and the walk-assist feature is enabled
- **AND** cruise state is set when the flag is set, cruise is enabled for the current mode (off-road: `ui8_cruise_feature_enabled`, street: `ui8_street_mode_cruise_enabled`), and wheel speed is at least `CRUISE_THRESHOLD_SPEED_X10` (90, 9.0 km/h); cruise then replaces the walk state

Defaults: `DEFAULT_VALUE_WALK_ASSIST_FEATURE_ENABLED` = 1, `DEFAULT_VALUE_CRUISE_FEATURE_ENABLED` = 0. The transmitted flag bits are in `display-motor-uart-protocol`; motor-side effect **[UNVERIFIED]**.

_Source: `firmware/common/src/mainscreen.c` `anyscreen_onpress()` lines 467-471, `walk_assist_state()` lines 1530-1542; `firmware/common/src/state.c` lines 236-262; `firmware/common/include/mainscreen.h` line 19; `firmware/common/include/eeprom.h` lines 353-354_

### Requirement: Lights toggle by holding UP
The display SHALL toggle the lights state on `UP_LONG_CLICK` when the Lights feature is enabled and SHALL switch the backlight brightness to match.

#### Scenario: Lights and backlight
- **WHEN** `UP_LONG_CLICK` arrives on a main screen, the startup-assist lights-restore flag is 0, and `ui_vars.ui8_lights_enabled` is 1 (default `DEFAULT_VALUE_LIGHTS_ENABLED` = 1)
- **THEN** `ui_vars.ui8_lights` is inverted and `set_lcd_backlight()` sets the backlight to `ui8_lcd_backlight_on_brightness` when lights are on, else `ui8_lcd_backlight_off_brightness`
- **AND** `lcd_set_backlight_intensity()` divides the value by 5, clamps it to 1..20 and writes `TIM_SetCompare2(TIM3, value * 2000)` (period 40000, about 100 Hz PWM), giving 5 % to 100 % in 5 % steps
- **AND** defaults on the 860C are on = 20 and off = 80 (SW102: 80 and 40); menu range 5-100, step 5 ("Brightness on" / "Brightness off")
- **AND** the lights bit in the motor frame follows `ui8_lights` (see `display-motor-uart-protocol`)

_Source: `firmware/common/src/mainscreen.c` lines 473-478; `firmware/common/src/state.c` `set_lcd_backlight()` lines 88-93; `firmware/860C_850C/src/lcd.c` `lcd_set_backlight_intensity()` lines 72-89; `firmware/common/include/eeprom.h` lines 401-405, 416; `firmware/common/src/configscreen.c` lines 348-349_

### Requirement: Manual startup assist by holding UP
The display SHALL start manual startup assist on a long UP press when the Startup assist feature is not "disable", and SHALL hold it while UP stays pressed.

#### Scenario: Startup assist start sequence
- **WHEN** `UP_LONG_CLICK` arrives, `ui8_startup_assist_feature_enabled != DISABLED` (default 0; 1 manual, 2 semi-auto, 3 auto, 4 extended) and the manual flag is 0
- **THEN** the delay flag is set, its counter is 0 and the manual timeout is 1
- **AND** with lights disabled the manual flag (`ui8_startup_assist_man_flag`) is set at once
- **AND** with lights enabled, the lights were toggled by the same long press, and after 20 ticks of 100 ms (2 s) `startup_assist_state()` sets the manual flag and undoes the lights toggle (`ui8_startup_assist_lights_restore = 1`)
- **AND** while UP is pressed the manual timeout is 4 (0.4 s); after release it counts down and clears the manual flag, delay flag and restore flag
- **AND** while the manual flag is set, `UP_CLICK` does not change the assist level

So with lights enabled, manual startup assist starts about 3.5 s after pressing UP (1.5 s long press + 2 s). The repository manual states "4 seconds" (2 s lights + 2 s); code uses the 1.5 s `TIME_1`.

_Source: `firmware/common/src/mainscreen.c` lines 473-490, 672, 1544-1680 (manual part lines 1626-1662); `firmware/common/include/state.h` lines 30-33; `firmware/common/include/eeprom.h` line 379_

### Requirement: Virtual throttle through the alternate field
The display SHALL enter a virtual-throttle state on `ONOFFUP_LONG_CLICK` and, in that state, SHALL let UP and DOWN clicks change the virtual throttle value instead of the assist level.

#### Scenario: Entering and leaving
- **WHEN** `ONOFFUP_LONG_CLICK` arrives with alternate-field state 0
- **THEN** state 1 starts; `alternatField()` (every 100 ms) goes to state 6 (shows the label "throttle", then state 7) only if the throttle feature is enabled and not in street mode, or `street_mode_throttle_enabled != DISABLED`; otherwise it goes 4, 5, 0 (the assist-level field is only hidden and shown again)
- **AND** in state 7, `ONOFFUP_LONG_CLICK` again restarts via state 1
- **AND** in state 7, `ONOFF_LONG_CLICK` does NOT power off: it sets `ui8_throttle_virtual = 0`, clears the increment permission and returns through states 4, 5, 0
- **AND** the entry gesture is not gated by the Hotkey setting in code (see Known gaps)

**Not active:** the "max power" alternate-field states 2 and 3 are commented out (`/* ... */`), so the entry never shows a max-power value.

_Source: `firmware/common/src/mainscreen.c` `onPressAlternateField()` lines 497-600, `alternatField()` lines 790-843; `firmware/common/include/screen.h` lines 602-603_

### Requirement: Virtual throttle value keys and timeout
The display SHALL change the virtual throttle value only after a long UP press has granted permission, in steps of `ui8_throttle_virtual_step`, and SHALL reset it to 0 one second after UP and DOWN are both released.

#### Scenario: Increment and decrement rules in state 7
- **WHEN** in state 7 `UP_LONG_CLICK` arrives and increments are not yet permitted
- **THEN** permission is granted, it is treated as an `UP_CLICK` and the release timeout counter is set to 50 ticks (1 s)
- **AND** `UP_CLICK` adds `ui8_throttle_virtual_step` (default 5, menu range 1-100), capped at 100; `DOWN_CLICK` subtracts it, floored at 0; both only when permission is granted and assist level is above 0
- **AND** `UP_CLICK` and `DOWN_CLICK` are always reported handled in state 7, and `UP_LONG_CLICK` / `DOWN_LONG_CLICK` are swallowed, so walk assist and the lights toggle are unavailable
- **AND** `handle_buttons()` resets the counter to 50 while UP or DOWN is pressed, decrements it per tick while both are released, and at 0 sets permission to 0 and `ui8_throttle_virtual = 0`
- **AND** `ui8_throttle_virtual` (0..100) is converted to 0..255 for the motor frame, and forced to 0 when the throttle feature is off, in street mode without street throttle, at assist level 0, or when the "6km/h only" rule applies above `MAX_SPEED_WITHOUT_PEDALING_x10`; other motor-side effects **[UNVERIFIED]**; frame layout in `display-motor-uart-protocol`

_Source: `firmware/common/src/mainscreen.c` lines 497-507, 583-617, 1756-1766; `firmware/common/src/configscreen.c` line 315; `firmware/common/src/state.c` lines 360-374_

### Requirement: Street-mode toggle by hotkey
The display SHALL toggle street mode when ON/OFF and DOWN are held together (`ONOFFDOWN_LONG_CLICK`) on a main screen, only if the street-mode function and the Hotkey are both enabled.

#### Scenario: Hotkey press
- **WHEN** `ONOFFDOWN_LONG_CLICK` reaches `onPressStreetMode()`
- **THEN** if `ui_vars.ui8_street_mode_function_enabled` and `rt_vars.ui8_street_mode_hotkey_enabled` are both 1, `ui_vars.ui8_street_mode_enabled` is inverted, copied to `rt_vars.ui8_street_mode_enabled`, and `mainScreenOnDirtyClean()` redraws
- **AND** the event is reported handled even when the function or the hotkey is disabled, so it is consumed silently
- **AND** no password check is done in this handler
- **AND** the gesture is not available in the configuration menu (the event stays pending there)

Street mode limits (speed, power, throttle, cruise) are documented in `config-menus` and `display-motor-uart-protocol`.

_Source: `firmware/common/src/mainscreen.c` `onPressStreetMode()` lines 639-655; `firmware/common/include/screen.h` line 604_

### Requirement: Hotkey setting and defaults
The display SHALL keep one configurable hotkey switch, "Hotkey" in the Bike menu, that enables the street-mode hotkey; it SHALL be disabled by default.

#### Scenario: Setting storage and defaults
- **WHEN** the Hotkey item is "disable" or "enable"
- **THEN** it maps to `ui8_street_mode_hotkey_enabled` 0 or 1, stored in `bit_data_2` bit 7
- **AND** defaults are `DEFAULT_STREET_MODE_HOTKEY_ENABLE` = 0, `DEFAULT_STREET_MODE_FUNCTION_ENABLE` = 1 (bit 3), `DEFAULT_STREET_MODE_ENABLE` = 1, `DEFAULT_STREET_MODE_ENABLE_AT_STARTUP` = 1
- **AND** when "Enable at startup" is set, street mode is forced on at load (`eeprom_init_variables()`), even if the stored street-mode bit is 0
- **AND** there is no other hotkey setting: the virtual-throttle gesture, the config-entry gesture and the lights/walk gestures are fixed in code

_Source: `firmware/common/src/configscreen.c` line 28; `firmware/common/src/eeprom.c` lines 556-575, 1005-1012; `firmware/common/include/eeprom.h` lines 418-425, 473-480_

### Requirement: Hotkey and Bike-menu edits depend on the password state
The display SHALL copy the Bike-menu values (including Hotkey, Street mode, Enable at startup) from the UI copy to the real-time copy only after the password is confirmed, or when no password is active, or at first screen initialisation.

#### Scenario: Password gate for Hotkey edits
- **WHEN** the Hotkey value is edited in the Bike menu
- **THEN** `copy_rt_to_ui_vars()` copies `ui8_street_mode_hotkey_enabled`, `ui8_street_mode_enabled` and `ui8_street_mode_enabled_on_startup` into `rt_vars` only if (`ui8_confirm_password` and `ui8_password_confirmed`) or (password not enabled and not changed) or `ui8_g_screen_init_flag`
- **AND** `onPressStreetMode()` tests `rt_vars.ui8_street_mode_hotkey_enabled`, so a changed Hotkey does not act until it reaches `rt_vars`
- **AND** when the gate is closed, the `else` branch copies the same values back from `rt_vars` to `ui_vars` (Hotkey, Street mode, Enable at startup, wheel circumference, assist with error) and forces the edit mode to `STREET`, so the edit is reverted on the next 100 ms pass
- **AND** with the default password enabled (default 1000, `DEFAULT_VALUE_PASSWORD_ENABLED` = 1) and unchanged, the gate is closed until a login, so the edit does not stick

_Source: `firmware/common/src/state.c` `copy_rt_to_ui_vars()` lines 1079-1090 (gate), 1141-1148 (revert); `firmware/common/src/mainscreen.c` line 644; `firmware/common/include/eeprom.h` lines 383-386_

### Requirement: Entering the configuration menu
The display SHALL open the configuration menu when ON/OFF, UP and DOWN are held together, or (at assist level above 0) when M is held long.

#### Scenario: Entry gestures and side effects
- **WHEN** `ONOFFUPDOWN_LONG_CLICK` arrives, or `M_LONG_CLICK` arrives with assist level above 0, and no screen handler claimed it
- **THEN** `ui8_configuration_flag` is set, `update_last_errors()` runs, `offroad_or_street_edit_mode` is set to 1 in `rt_vars` and `ui_vars` (street), `copy_street_to_bike()` runs and `screenShow(&configScreen)` is called
- **AND** `ONOFFUPDOWN_LONG_CLICK` works on every screen that does not claim it, including the boot screen (after the first release) and the menu itself (it reopens `configScreen`); it is not gated by motor state
- **AND** at assist level 0 `M_LONG_CLICK` starts customizing instead (`onPressCustomizing()` runs first)

_Source: `firmware/common/src/mainscreen.c` `appwide_onpress()` lines 1731-1741; `firmware/common/include/screen.h` lines 599-601_

### Requirement: Field customizing keys at assist level 0
The display SHALL let the user change the shown main-screen fields with M long press, UP/DOWN click and ON/OFF click, only while assist level is 0.

#### Scenario: Customizing key map
- **WHEN** assist level is 0 on a main screen
- **THEN** `M_LONG_CLICK` (start, no field selected) calls `selectNextCustomizableField(false)`, selecting the first customizable field
- **AND** `UP_CLICK` / `DOWN_CLICK` change the selected field's value through `changeCurrentCustomizableField(1 or 0)` (wrapping), or change the graph X-axis scale when X-axis customizing is active (`x_axis_scale_config` = (value + 1) mod 4 for UP; value - 1, with 0 going to 3, for DOWN)
- **AND** `ONOFF_CLICK` selects the next customizable field (`selectNextCustomizableField(true)`, at most `CUSTOMIZABLE_FIELDS_MAX_NUMBER` = 5, wrapping)
- **AND** `UPDOWN_LONG_CLICK` toggles X-axis customizing of the selected graph
- **AND** `M_LONG_CLICK` again (stop) ends customizing and calls `curScreen->onCustomized()` (saves to EEPROM)
- **AND** the meaning of the fields and graphs is in `configurable-fields`

_Source: `firmware/common/src/screen.c` `onPressCustomizing()` lines 2079-2151, `selectNextCustomizableField()` line 2003, `changeCurrentCustomizableField()` line 2040, `changeXAxis()` lines 2063-2072; `firmware/common/include/screen.h` lines 600-601_

### Requirement: Customizing stop path dereferences possibly NULL pointers
The display SHALL run the customizing stop branch unconditionally on `M_LONG_CLICK` once a field is selected, including a write through `g_CustomizingGraphXAxis`.

#### Scenario: Stop branch in normal and X-axis mode
- **WHEN** `M_LONG_CLICK` stops customizing while `g_CustomizingGraphXAxis` is NULL (the normal case)
- **THEN** the code executes `g_CustomizingGraphXAxis->rw->dirty = true` with no NULL check
- **AND** in X-axis mode `g_curCustomizingField` is NULL and the branch reads `g_curCustomizingField->customizable...` without a check

**Quirk:** this is a NULL-pointer dereference in the source. The runtime effect on the STM32F103 (read of address 0, write to the resulting address) **[UNVERIFIED]** (not run; the feature is reported as working in the manual).

_Source: `firmware/common/src/screen.c` `onPressCustomizing()` lines 2118-2130 (stop branch)_

### Requirement: Configuration menu navigation keys
The display SHALL navigate the configuration menu with UP click (previous item), DOWN click (next item), M click (open / edit) and ON/OFF click (commit and go up one level).

#### Scenario: Menu key map
- **WHEN** the configuration menu is active and no field is being edited
- **THEN** `UP_CLICK` moves the selection up and `DOWN_CLICK` moves it down; the selection does not wrap (it stops at first and last item) and the visible window scrolls with it
- **AND** `M_CLICK` on an editable, not read-only item starts editing; on a sub-menu item it enters that menu; on a read-only item nothing happens
- **AND** `ONOFF_CLICK` calls `setActiveEditable(NULL)` and `exitScrollable()`: it goes up one menu level; at the top level it leaves the menu and shows the main screen that was active before (via `showNextScreen()` with `ui8_configuration_flag`)
- **AND** `ONOFF_LONG_CLICK` is not claimed by the menu, so it powers the display off (with EEPROM save)
- **AND** `UP_LONG_CLICK` and `DOWN_LONG_CLICK` do nothing in the menu (they stay pending)
- **AND** on leaving the menu, `configExit()` saves the variables to EEPROM and, if the motor is ready, triggers the motor configuration upload (`MOTOR_INIT_SET_CONFIGURATIONS`)

_Source: `firmware/common/src/screen.c` `onPressScrollable()` lines 1926-1985, `exitScrollable()` lines 430-448; `firmware/common/src/configscreen.c` `configExit()` (around line 649); `firmware/common/include/screen.h` lines 595-598_

### Requirement: Edit mode start, commit and no cancel
The display SHALL start editing a field with M click and SHALL commit the value on M click or ON/OFF click; there is no cancel.

#### Scenario: Leaving edit mode
- **WHEN** a field is being edited (`curActiveEditable`) and `M_CLICK` arrives
- **THEN** `onPressEditable()` calls `setActiveEditable(NULL)`, which runs `onSetEditable` (if any) and `setEditableNumber()` and so saves the value
- **AND** `ONOFF_CLICK` while editing is not claimed by `onPressEditable()`; `onPressScrollable()` then commits the value and leaves the menu level
- **AND** `UP_CLICK` / `DOWN_CLICK` events are claimed by `onPressEditable()` but do nothing there (value changes come from polling, next requirement)
- **AND** every exit path commits the edited value; the original value is not restored

_Source: `firmware/common/src/screen.c` `onPressEditable()` lines 1877-1909, `setActiveEditable()` lines 1850-1875; `firmware/common/include/screen.h` lines 595-596_

### Requirement: Value change and auto-repeat while editing
The display SHALL change the edited value in the field render routine, once per blink interval (about 300 ms) while UP or DOWN is physically held, and SHALL use a 10-times larger step after 10 steps.

#### Scenario: Polling rule
- **WHEN** an editable field is active and `blinkChanged` is true (every third `screenUpdate()`, `BLINK_INTERVAL_MS` 300 / `UPDATE_INTERVAL_MS` 100)
- **THEN** if UP is pressed, `cnt_up` is incremented (saturating at 255) and `changeEditable(true, cnt_up > 10)` applies one step; DOWN is the same with `cnt_down` and `changeEditable(false, ...)`; the counter resets to 0 when the button is not pressed at that poll
- **AND** the first 10 polls use the normal step and later polls use 10 times the step (about the 11th poll, roughly 3.3 s of holding)
- **AND** numeric fields use `inc_step` (0 means 1) and wrap from max to min and min to max; enum fields wrap from the last to the first option and back
- **AND** a click shorter than the poll interval may produce no change because no event is used for the change **[Likely]**
- **AND** if both UP and DOWN are held, both are applied in the same poll (up then down)

_Source: `firmware/common/src/screen.c` lines 1138-1160 (poll), `changeEditable()` lines 772-807, `screenUpdate()` lines 2197-2211; `firmware/common/include/screen.h` lines 165, 171_

### Requirement: Password and digit entry use the normal edit keys
The display SHALL enter a password as an ordinary editable number 1000-9999 with the same UP, DOWN, M and ON/OFF keys, with no dedicated digit entry.

#### Scenario: Password flow inputs
- **WHEN** the Bike menu item "Password" (`ui16_entered_password`, range 1000-9999) is edited and "Confirm" is set with the values "logout", "login", "wait", "change" (0..3 as `LOGOUT`, `LOGIN`, `WAIT`, `CHANGE` in `state.h`)
- **THEN** `password_check()` (every 100 ms from `screen_clock()`) evaluates the state only while the menu was entered (`ui8_configuration_flag`) and the password feature is enabled
- **AND** whenever the menu is not active or the password feature is disabled, `password_check()` sets `ui16_entered_password` to 0 and `ui8_confirm_password` to `LOGOUT`
- **AND** with "Confirm" = "logout" and a non-zero entered password, the state moves to "wait"; "change" stores the entered password (not 1000) as the new password and sets `ui8_password_changed` only if the user is already logged in or in first-time state
- **AND** "Reset" = "yes" (`ui8_reset_password`) auto-clears after 100 calls (about 10 s); the reset itself takes effect at next boot via the EEPROM `bit_data_3` bit 6 check (resets the saved password to 1000 and clears the password-enabled and changed bits)
- **AND** the password rules (default 1000, changed flag) and the menu are in `config-menus`

_Source: `firmware/common/src/configscreen.c` lines 36, 50-52; `firmware/common/src/mainscreen.c` `password_check()` lines 2106-2149; `firmware/common/src/eeprom.c` lines 499-507; `firmware/common/include/state.h` lines 67-70; `firmware/common/include/eeprom.h` lines 383-386_

### Requirement: Boot screen button behavior
The display SHALL leave the boot screen only when the motor initialisation state allows it and ON/OFF is released, and SHALL show the motor firmware version while ON/OFF is still held.

#### Scenario: Boot screen exit
- **WHEN** `g_motor_init_state` is `MOTOR_INIT_WAIT_GOT_CONFIGURATIONS_OK`, `MOTOR_INIT_READY` or `MOTOR_INIT_SIMULATING`
- **THEN** `bootScreenOnPreUpdate()` calls `buttons_clear_all_events()` and `showNextScreen()` when `buttons_get_onoff_state() == 0`
- **AND** while ON/OFF is pressed, and the state is `WAIT_GOT_CONFIGURATIONS_OK` or `READY`, the status line shows "TSDZ2 firmware: %u.%u.%u" (major, minor, patch)
- **AND** in any motor error state the boot screen is not left by buttons
- **AND** `ONOFF_LONG_CLICK` (power off) and `ONOFFUPDOWN_LONG_CLICK` (menu) are dispatched on the boot screen through `appwide_onpress()` after the first release; `ONOFF_CLICK` does nothing there until the motor state is ready
- **AND** leaving the boot screen sets `m_assist_level_change_timeout = 50` (5 s, shown on SW102 only)

The boot error texts are in `screens-navigation`.

_Source: `firmware/common/src/mainscreen.c` `bootScreenOnPreUpdate()` lines 360-382, `bootScreenOnExit()` lines 384-387_

### Requirement: Fault screen button behavior
The display SHALL, on the fault (panic) screen, poll the ON/OFF click but take no action on the 860C, so the screen stays until power is removed.

#### Scenario: Fault loop
- **WHEN** `fault_handler()` ends in its infinite loop after showing the fault screen
- **THEN** it calls `buttons_clear_all_events()` once, then in a tight loop tests `buttons_get_onoff_click_event()` and calls `buttons_clock()`
- **AND** the non-SW102 branch is an empty statement (`; // FIXME`), so ON/OFF does nothing; SW102 resets the MCU there
- **AND** the loop has no 20 ms pacing and does not run `main_idle()`, so the tick rate is not 20 ms and ON/OFF long press does not power the display off from this loop
- **AND** whether the hardware cuts power on a long ON/OFF press independently of firmware **[UNVERIFIED]** (hardware)

_Source: `firmware/common/src/fault.c` lines 117-130_

### Requirement: Power off by long ON/OFF press
The display SHALL power itself off when `ONOFF_LONG_CLICK` is not claimed by any screen handler, which includes main screens, the configuration menu, edit mode and customizing.

#### Scenario: Power-off sequence
- **WHEN** `ONOFF_LONG_CLICK` (held about 1.5 s or more) reaches `appwide_onpress()`
- **THEN** `lcd_power_off(1)` sets `ui32_wh_x10_offset = ui32_wh_x10`, calls `eeprom_write_variables()`, fills the screen black (`UG_FillScreen(0)`), sets backlight intensity 0, calls `system_power(0)` and loops forever
- **AND** in virtual-throttle state 7 the long press stops the virtual throttle instead
- **AND** `ONOFF_LONG_CLICK` does not power off when a handler claims it first (on 850C builds the menu claims it to exit)

**Quirk:** `lcd_set_backlight_intensity(0)` is clamped to level 1 (5 %), so the backlight is not actually 0 before the power is cut. **[Likely]** (derived from the clamp; the power cut follows immediately).

_Source: `firmware/common/src/mainscreen.c` lines 1705-1712; `firmware/860C_850C/src/lcd.c` `lcd_power_off()` lines 92-109, `lcd_set_backlight_intensity()` lines 72-89_

### Requirement: Automatic power-off
The display SHALL power itself off after "Auto power off" minutes without activity; the value 0 disables this.

#### Scenario: Inactivity counter
- **WHEN** `automatic_power_off_management()` runs (each `main_idle()` at least 100 ms after the previous call)
- **THEN** with `ui8_lcd_power_off_time_minutes` != 0, the counter restarts if wheel speed > 0, battery current > 0, braking, or `buttons_get_events() != 0`; otherwise it increments by 1 per call
- **AND** at `minutes * 10 * 60` calls `lcd_power_off(1)` runs; with 100 ms per call that is the set minutes, but the real call period is about 105 ms (5 ticks of 21 ms) **[Likely]**, so the timeout is about 5 % longer
- **AND** default `DEFAULT_VALUE_LCD_POWER_OFF_TIME` = 30 minutes; menu "Auto power off", 0-255 mins
- **AND** a handled button press is cleared within one tick, so it restarts the counter only if `automatic_power_off_management()` falls in that window **[Likely]**; pending unhandled events restart it continuously

_Source: `firmware/common/src/state.c` `automatic_power_off_management()` lines 1352-1373; `firmware/common/src/mainscreen.c` lines 1795-1799; `firmware/common/include/eeprom.h` line 398; `firmware/common/src/configscreen.c` line 351_

### Requirement: Automatic lights from the light sensor overrides the lights key
On the 860C builds the display SHALL set the lights state from its ambient light sensor every 100 ms while "Light sensor" is enabled, which overrides the manual lights toggle.

#### Scenario: Light-sensor thresholds
- **WHEN** `ui8_light_sensor_enabled` is 1 (default 0) and `auto_on_off_lights()` runs
- **THEN** threshold = `sensitivity * 30 + 1100` (ADC counts; `ADC_LIGHT_SENSOR_SCALE_DIV100` = 41 - 11, `ADC_LIGHT_SENSOR_LIGHT_DIV100` = 11 giving 1100), hysteresis = `ui8_light_sensor_hysteresis << 5`
- **AND** if `threshold - hysteresis <= ADC reading`, lights are set to 1 at once ("dark")
- **AND** else if `threshold + hysteresis >= ADC reading`, lights are set to 0 after 100 consecutive calls (`LIGHTS_OFF_DELAY_TIME`, 10 s)
- **AND** `set_lcd_backlight()` is called every time; defaults are sensitivity 60 and hysteresis 10 (stored value 0 or above 20 is replaced by 10 on load)

**Quirk:** the source comment says "adc value 1150" for the light constant, but `11 * 100` = 1100 is what is computed. **[Certain]**

_Source: `firmware/common/src/mainscreen.c` `auto_on_off_lights()` lines 2189-2220; `firmware/common/include/eeprom.h` lines 408-411; `firmware/common/src/eeprom.c` lines 897-902_

### Requirement: Backlight brightness is edited live from the menu
The display SHALL apply the new backlight brightness immediately when the value of "Brightness on" or "Brightness off" is committed in the menu.

#### Scenario: Brightness edit callbacks
- **WHEN** an edit of "Brightness on" or "Brightness off" is committed (M or ON/OFF click)
- **THEN** `onSetEditable` stores the value into `ui_vars.ui8_lcd_backlight_on_brightness` or `..._off_brightness` and calls `set_lcd_backlight()`
- **AND** the edit range is 5-100 with `inc_step` 5
- **AND** there is no other button-driven brightness control on the 860C (no dimming key, no auto dim); the lights key only selects between the two stored values

_Source: `firmware/860C_850C/src/mainscreen-850.c` lines 532-542; `firmware/common/src/configscreen.c` lines 348-349_

### Requirement: No software wake-up or sleep state
The display SHALL NOT implement a sleep or wake-up state; the display is either powered by the hold pins or completely off.

#### Scenario: Power states
- **WHEN** the display is off
- **THEN** the only way back on is the hardware power-on path; the firmware has no code that runs while off **[UNVERIFIED]** (hardware latch)
- **AND** there is no screen-off or low-power mode with wake by button in the 860C code
- **AND** no button combination at boot enters a bootloader or recovery mode: the 860C build contains no boot-time button combination

Bootloader-compatible builds relocate the vector table to 0x5000 (`USE_WITH_BOOTLOADER`), which is a build option, not a button feature.

_Source: `firmware/860C_850C/src/main.c` lines 43-46, 49-62; `firmware/860C_850C/src/Makefile` lines 66-67_

### Requirement: Compiled-out or unreachable input code
The display SHALL NOT run several input-related code paths that exist in the source but are compiled out or never called.

#### Scenario: Inventory of inactive input code
- **WHEN** the 860C build is compiled
- **THEN** **Not active:** `power_off_management()` in `lcd.c` (ON/OFF long click with UP and DOWN released on the main screen) is declared and defined but never called
- **AND** **Not active:** the `buttons_get_onoff_state() == 0` condition in `motor_init()` exists only under `DEBUG_TSDZ2_FIRMWARE`, which is commented out
- **AND** **Not active:** `buttons_init()`, `buttons_get_up_click_long_click_event()`, `buttons_get_down_click_long_click_event()` and their clear functions are declared in `buttons.h` with no definition
- **AND** **Not active:** `ONOFF_CLICK_LONG_CLICK` is generated but has no consumer (only cleared at the first-release swallow)
- **AND** **Not active:** the alternate-field states 2 and 3 (max power) are in a comment block
- **AND** `firmware/860C_850C/src/mainscreen-850.c` is part of the 860C build but contains no button logic except the brightness callbacks

_Source: `firmware/860C_850C/src/lcd.c` lines 59-67; `firmware/common/src/state.c` lines 32, 1606; `firmware/common/include/buttons.h`; `firmware/common/src/mainscreen.c` lines 513-568, 819-832_

### Requirement: 850C key mapping differs from the 860C
The 850C builds SHALL have no M button and SHALL use different `SCREENCLICK_*` assignments for menu, edit and customizing keys.

#### Scenario: Macro differences for DISPLAY_850C / DISPLAY_850C_2021
- **WHEN** the firmware is built for 850C
- **THEN** the mapping changes as follows; everything else is as on the 860C

| Action | 860C | 850C |
|---|---|---|
| Start / stop editing | `M_CLICK` | `ONOFF_CLICK` |
| Exit menu level | `ONOFF_CLICK` | `ONOFF_LONG_CLICK` |
| Start customizing | `M_LONG_CLICK` | `UPDOWN_LONG_CLICK` |
| Stop customizing | `M_LONG_CLICK` | `ONOFF_LONG_CLICK` |
| Configuration entry | `ONOFFUPDOWN_LONG_CLICK` | `ONOFFUPDOWN_LONG_CLICK` |
| Next screen / virtual throttle / street mode | same | same |

- **AND** on 850C the menu claims `ONOFF_LONG_CLICK` to exit, so power off by long press is not reached inside the menu

_Source: `firmware/common/include/screen.h` lines 606-616_

### Requirement: SW102 input differs
The SW102 build SHALL read its buttons through the nRF SDK `PollButton()` interface and is otherwise outside this specification.

#### Scenario: Out-of-scope note
- **WHEN** the SW102 build is compiled
- **THEN** `screen.h` selects the same `SCREENCLICK_*` macros as the 860C, but the button sampling, power hold and fault reset use SW102-specific code under `firmware/SW102`, and the SW102 shows the assist level for `m_assist_level_change_timeout`

_Source: `firmware/common/include/screen.h` lines 587-604; `firmware/common/src/fault.c` lines 120-127_

## Known gaps and uncertainties

- Tick period: the real `main_idle()` period is at least 21 ms because of the strict `> 20` test; the true value depends on `main_idle()` run time (comment says about 11 ms, 2019) **[UNVERIFIED]**. All real-time values in this spec assume 21 ms per tick.
- Hardware: pull-up resistors, how the first ON/OFF press powers the board, what happens to power in the fault screen, and whether hardware enforces a long-press cut-off are not visible in firmware **[UNVERIFIED]**.
- Combination order (UP/DOWN before ON/OFF) is derived from counter arithmetic in `buttons.c`; it agrees with the manual text but was not measured on a device.
- Sticky-event effects on auto power-off and on a possible late `ONOFF_LONG_CLICK` after a pending `ONOFFUP_LONG_CLICK` / `ONOFFDOWN_LONG_CLICK` in the menu are derived from code, not observed.
- The NULL dereference in the customizing stop branch may or may not misbehave on the real MCU **[UNVERIFIED]**.
- Whether a short click (shorter than the 300 ms blink poll) changes a value in edit mode was derived from code, not observed.
- Motor-side effects of walk assist, cruise, startup assist and virtual throttle are not verified here; see `display-motor-uart-protocol`. Walk-assist flag forwarding conditions are as read from `state.c` lines 236-262.
- Repository manual (`manuals/TSDZ2-OSF-V20.1C.5-2-860C-Display-Configuration-Guide.pdf`, secondary source) disagrees with the code in these places; the code is specified above:
  - it says virtual throttle needs the Hotkey enabled; the code in `onPressAlternateField()` does not test `ui8_street_mode_hotkey_enabled`;
  - it says "Exit: POWER long press to go back" in the menu; the 860C code exits with `ONOFF_CLICK`, and `ONOFF_LONG_CLICK` powers off (the manual wording matches the 850C mapping);
  - it says valid passwords are 1001-9999; the menu range is 1000-9999 and 1000 is the default;
  - it says the lights turn on after 2 s of holding UP, and that with the Lights option disabled Startup assist starts after 2 s; the long-press threshold in code is `TIME_1` = 1500 ms for both;
  - it describes the virtual throttle as available "in Motor max power mode"; that mode (alternate-field states 2 and 3) is commented out in the code, so only the throttle value is reachable;
  - it says to enter the menu by holding UP and DOWN and then "immediately" long-pressing POWER; this matches the derived combination order (UP/DOWN first).
- The Endless Sphere forum thread (mbrusa) was opened once (first page); it contained no button or hotkey design statements, so this spec contains no `[FORUM-ONLY]` statements.
- Variant differences V12 and V13 were verified only for pins and power-hold outputs; no other input difference between 860C variants was found in the code.
