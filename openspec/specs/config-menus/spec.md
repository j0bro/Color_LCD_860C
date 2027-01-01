# Configuration Menus Specification

## Purpose
Baseline of the AS-BUILT configuration menu system of the TSDZ2 OSF 860C colour display firmware (STM32F103, ugui): menu tree, item types, ranges, defaults, editing mechanics, password and street-mode restrictions, reset actions, EEPROM persistence and hand-over of settings to the motor. Code is the source of truth; quirks are marked **Quirk:**, compiled-out code **Not active:**, unverifiable claims **[UNVERIFIED]**. The 850C differs only where noted; SW102 is out of scope. Related capabilities: `screens-navigation`, `configurable-fields`, `buttons-hotkeys`, `display-motor-uart-protocol`.

## Requirements

### Requirement: Build variant scope
The 860C configuration menu SHALL be the `#ifndef SW102` branch of `configscreen.c`; only the light-sensor items and the automatic-lights logic are restricted to the 860C build variants, and there are NO runtime visibility conditions on any item.

#### Scenario: Compile-time differences
- **WHEN** the firmware is built with `-DDISPLAY_860C`, `-DDISPLAY_860C_V12` or `-DDISPLAY_860C_V13`
- **THEN** the items "Light sensor", "Light sensitivity %" and "Light hysteresis %" exist in the "Various" menu and `auto_on_off_lights()` is active
- **AND** every other item is present regardless of motor type, street mode, password state or riding mode (the password/street restrictions act on the edited value, not on item visibility)

#### Scenario: Other builds
- **WHEN** the build is `DISPLAY_850C` or `DISPLAY_850C_2021`
- **THEN** the same menu tree is used without the light-sensor items, and `DEFAULT_VALUE_LIGHT_SENSOR_SENSITIVITY`/`_HYSTERESIS` are not defined
- **AND** the button mapping for start/stop edit and exit differs (see `buttons-hotkeys`)
- **AND** for SW102 (out of scope) labels are shorter, there are no trip auto-reset or service items, no "Variables" menu, a separate "Torque cal" submenu and a "Reset BLE" item, and the backlight defaults are 80/40

_Source: `firmware/common/src/configscreen.c` (`#ifndef SW102`, `#if defined(DISPLAY_860C...)` blocks); `firmware/common/include/eeprom.h:408-412`; `firmware/860C_850C/src/Makefile`_

### Requirement: Entering the configuration screen
The display SHALL open the configuration screen when the enter-configurations button event occurs, or when the start-customizing event occurs while `ui_vars.ui8_assist_level` is non-zero, and SHALL then force the Edit mode to STREET.

#### Scenario: Entry actions
- **WHEN** `appwide_onpress()` sees `SCREENCLICK_ENTER_CONFIGURATIONS`, or `SCREENCLICK_START_CUSTOMIZING` with `ui8_assist_level != 0`, and no screen/menu handler consumed the event first
- **THEN** `ui8_configuration_flag` is set to 1
- **AND** `update_last_errors()` refreshes the history-error items
- **AND** `rt_vars` and `ui_vars` `ui8_offroad_or_street_edit_mode` are both set to 1 (STREET)
- **AND** `copy_street_to_bike()` loads the street limits into the Bike-menu edit variables
- **AND** `screenShow(&configScreen)` is called and the event is consumed

#### Scenario: Event ordering in appwide_onpress
- **WHEN** a button event arrives
- **THEN** `screenOnPress()` runs first (active editable, then scrollable, then customizing when `ui8_assist_level == 0`, then the current screen), and `appwide_onpress()` runs only if it was not handled
- **AND** inside `appwide_onpress()` the order is: `ONOFF_LONG_CLICK` → `lcd_power_off(1)`; next-screen event (only when `g_motor_init_state` is READY or SIMULATING); then configuration entry
- **AND** the button event values are defined in `buttons-hotkeys` (860C: enter = `ONOFFUPDOWN_LONG_CLICK`, edit start/stop = `M_CLICK`, exit = `ONOFF_CLICK`, `screen.h` ~595-616)

_Source: `firmware/common/src/mainscreen.c` `appwide_onpress()` (1705-1738), `handle_buttons()` (~1744); `firmware/common/include/screen.h` `SCREENCLICK_*`; `firmware/common/src/screen.c` `screenOnPress()` (2153)_

### Requirement: Root menu and top-level order
The configuration screen SHALL show one scrollable root titled "Configurations" whose 14 top-level entries appear in a fixed order.

#### Scenario: Top-level entries (860C)
- **WHEN** the configuration screen is shown
- **THEN** the entries are, in order:

| # | Title | Kind | Table |
|---|---|---|---|
| 1 | "Trip memories" | submenu | `tripMenus` |
| 2 | "Bike" | submenu | `bikeMenus` |
| 3 | "Battery" | submenu | `batteryMenus` |
| 4 | "SOC" | submenu | `batterySOCMenus` |
| 5 | "Motor" | submenu | `motorMenus` |
| 6 | "Torque sensor" | submenu | `torqueSensorMenus` |
| 7 | "Assist level" | submenu | `assistMenus` |
| 8 | "Walk assist" | submenu | `walkAssistMenus` |
| 9 | "Startup BOOST" | submenu | `startupPowerMenus` |
| 10 | "Throttle/Temperature" | submenu | `motorTempMenus` |
| 11 | "Variables" | submenu | `variablesMenus` |
| 12 | "Various" | submenu | `variousMenus` |
| 13 | "Display" | submenu | `displayMenus` |
| 14 | "Technical" | submenu | `technicalMenus` |

#### Scenario: Street mode entry is not in the tree
- **WHEN** the top-level menu is built
- **THEN** there is no "Street mode" entry: `streetModeMenus` (items "Enable Mode", "Enable at startup", "Speed limit", "Motor power limit", "Throttle", "Cruise", "Hotkey enable") sits inside a `/* ... */` comment and the matching `topMenus` line is commented out
- **AND** **Not active:** the same variables are instead edited through the "Bike" menu

_Source: `firmware/common/src/configscreen.c` `topMenus` (599), `configRoot` (629), `streetModeMenus` (321, commented out)_

### Requirement: Menu item kinds and nesting depth
The menu engine SHALL support editable numeric items, editable enumeration items, read-only variants of both, and nested scrollables up to `MAX_SCROLLABLE_DEPTH` 3 (root, submenu, sub-submenu).

#### Scenario: Item macros
- **WHEN** a menu item is declared
- **THEN** `FIELD_EDITABLE_UINT(label, &var, units, min, max, .div_digits, .inc_step, .hide_fraction, .onSetEditable)` declares a numeric item, and `FIELD_EDITABLE_ENUM(label, &var, "opt0", "opt1", ...)` declares a 0-based option list
- **AND** `FIELD_READONLY_UINT/ENUM` set `read_only`; `FIELD_SCROLLABLE(label, array)` declares a submenu
- **AND** `inc_step` 0 means step 1; `min_value`/`max_value` are `uint32_t`; the field width (1, 2 or 4 bytes) is taken from `sizeof` of the target variable

#### Scenario: Depth used by the 860C menus
- **WHEN** the deepest paths are opened
- **THEN** "Assist level" → "Power assist"/"Torque assist"/"Cadence assist"/"eMTB assist", "Various" → "History errors" and "Variables" → "<variable>" (e.g. "Speed") are the only third-level menus, reaching depth 3

_Source: `firmware/common/include/screen.h` `FIELD_*` macros (~360-400); `firmware/common/src/screen.c:56` `MAX_SCROLLABLE_DEPTH`, `enterScrollable()` (407)_

### Requirement: Item selection and scrolling
The display SHALL move the highlighted entry one item up or down per UP/DOWN click inside a menu and SHALL NOT wrap at either end.

#### Scenario: Navigation
- **WHEN** no item is being edited and UP or DOWN is clicked
- **THEN** the selection moves by one entry and the visible window scrolls to keep it on screen; at the first or last entry the selection stays where it is
- **AND** the UP/DOWN roles are swapped when "Buttons invert" (`ui8_buttons_up_down_invert`) is "invert" (`buttons.c:39-88`; see `buttons-hotkeys`)

#### Scenario: Entering a submenu
- **WHEN** the start-edit event occurs on a scrollable entry with no active editable
- **THEN** `enterScrollable()` pushes it on the stack and forces a full relayout
- **AND** pixel layout, rows per page and scroll-window behaviour are **[UNVERIFIED]** here (rendering belongs to `screens-navigation`)

_Source: `firmware/common/src/screen.c` `onPressScrollable()` (1926), `enterScrollable()` (407)_

### Requirement: Leaving submenus and the configuration screen
The display SHALL leave the current submenu when the exit-scrollable event occurs, and SHALL leave the configuration screen (running `configExit`) when that event occurs at the root.

#### Scenario: Exit a submenu
- **WHEN** the exit event occurs while the scrollable stack depth is above 1
- **THEN** `setActiveEditable(NULL)` is called (stopping and committing any active edit), `exitScrollable()` pops the stack and the parent menu is shown again

#### Scenario: Exit the root
- **WHEN** the exit event occurs at the root "Configurations" menu
- **THEN** `showNextScreen()` is called: `g_showNextScreenPreviousIndex = g_showNextScreenIndex`, the index is advanced only if `ui8_configuration_flag` is 0, the flag is cleared and `screens[g_showNextScreenIndex]` is shown
- **AND** the outgoing screen's `onExit` (`configExit`) is executed by `screenShow()`, so the main screen shown is the one active before entering

_Source: `firmware/common/src/screen.c` `onPressScrollable()`, `exitScrollable()` (~430); `firmware/common/src/mainscreen.c` `showNextScreen()` (~1691)_

### Requirement: Starting and stopping edit mode
The display SHALL start editing the selected item when the start-edit event occurs on an editable, non-read-only item and SHALL stop editing when the stop-edit event occurs.

#### Scenario: Start edit
- **WHEN** the start-edit event (860C: `M_CLICK`) occurs on an editable item that is not `read_only`
- **THEN** `setActiveEditable(field)` converts the current value to display units once into `curEditableValueConverted` and the item starts blinking

#### Scenario: Read-only items
- **WHEN** the start-edit event occurs on a read-only item
- **THEN** nothing happens (no edit starts)

#### Scenario: Stop edit
- **WHEN** the stop-edit event (860C: `M_CLICK`) or the exit event occurs while an item is being edited
- **THEN** the edit ends and the value is committed (see "Commit on edit end")

_Source: `firmware/common/src/screen.c` `setActiveEditable()` (1850), `onPressEditable()` (1877), `onPressScrollable()` (1926); `firmware/common/include/screen.h` `SCREENCLICK_START_EDIT/STOP_EDIT`_

### Requirement: Value stepping and hold-to-repeat
The display SHALL change the edited value by one step on each blink tick while UP or DOWN is held, and SHALL multiply the step by 10 after the button has been held for more than 10 ticks.

#### Scenario: Stepping
- **WHEN** an item is being edited and UP (or DOWN) is held
- **THEN** `renderEditable()` applies one step per blink tick; `BLINK_INTERVAL_MS` 300 / `UPDATE_INTERVAL_MS` 100 gives one tick per 3 `screenUpdate()` calls (about every 300 ms)
- **AND** after more than 10 consecutive ticks (about 3.3 s) the step is multiplied by 10
- **AND** the step is `inc_step` (0 = 1) for numeric items and 1 for enumerations

#### Scenario: Short tap
- **WHEN** UP or DOWN is clicked briefly
- **THEN** `onPressEditable()` only marks the click as handled
- **AND** **Quirk:** the value changes only if a blink tick occurs while the button is physically held, so a very short tap may change nothing

_Source: `firmware/common/src/screen.c` `renderEditable()` (1098, hold-to-repeat block 1138-1160), `screenUpdate()` (2199-2211); `firmware/common/include/screen.h` `BLINK_INTERVAL_MS`, `UPDATE_INTERVAL_MS`_

### Requirement: Commit on edit end and no cancel
The display SHALL write the edited value back to its variable only when editing ends and SHALL provide no way to cancel or revert an edit.

#### Scenario: Commit order
- **WHEN** `setActiveEditable(NULL)` ends an edit
- **THEN** `onSetEditable(curEditableValueConverted)` (if defined) is called first and `setEditableNumber(..., withConversion=true)` stores the value afterwards
- **AND** the write-back happens even if the value was not changed
- **AND** the displayed converted value is a scratch copy; the target variable is not modified while stepping

#### Scenario: One-shot actions
- **WHEN** an action item (for example "Reset trip A") is set to "yes" and the edit is stopped
- **THEN** the flag variable becomes 1 and is consumed by the 100 ms polling in `screen_clock()` (see "One-shot action flags")

_Source: `firmware/common/src/screen.c` `setActiveEditable()` (1850-1876), `setEditableNumber()` (720), `changeEditable()` (772)_

### Requirement: Numeric range wrap
The display SHALL wrap a numeric item to the opposite limit when stepping goes outside `min_value`..`max_value`, subject to the unsigned-comparison quirk at a minimum of 0.

#### Scenario: Normal wrap
- **WHEN** the value is stepped below `min_value` (with `min_value > 0`) or above `max_value`
- **THEN** it becomes `max_value` (below min) or `min_value` (above max)

#### Scenario: Minimum 0 quirk
- **WHEN** `min_value` is 0 and the value is stepped below 0
- **THEN** **Quirk:** `v` is an `int` but `min_value`/`max_value` are `uint32_t`, so the comparison is unsigned; the `v < min` branch is false and the `v > max` branch wraps to `min` = 0, so the value sticks at 0 instead of wrapping to the maximum
- **AND** for items with `max_value` = `UINT32_MAX` ("Odometer", "Charge cycles") the value -1 is not wrapped and is stored as 0xFFFFFFFF

#### Scenario: Enumerations
- **WHEN** an enum item is stepped past its last or first option
- **THEN** it wraps to the first or last option respectively (range 0..numOptions-1)

_Source: `firmware/common/src/screen.c` `changeEditable()` (772)_

### Requirement: Display scaling with div_digits
The display SHALL show a numeric item as the stored integer divided by 10^`div_digits` and SHALL hide the fractional part only when `hide_fraction` is set.

#### Scenario: Scaling examples
- **WHEN** an item has `.div_digits = 1` and the stored value is 420
- **THEN** it is shown as 42.0 ("Low cut-off", volts)
- **AND** walk-assist "Speed N" (div 1) stored 25 is shown as 2.5 kph; "Wh/unit distance" (div 2) stored 500 is shown as 5.00
- **AND** min/max/step are expressed in the stored (raw) unit, not the displayed unit

_Source: `firmware/common/src/screen.c` `renderEditable()` (fraction rendering ~851-864), `getEditableNumber()` (601); `firmware/common/include/screen.h` `FIELD_EDITABLE_UINT`_

### Requirement: Metric and imperial unit conversion
The display SHALL convert editable values to imperial units for display, and back on commit, according to the item's unit string when the corresponding conversion flag is set.

#### Scenario: Conversion table
- **WHEN** `screenConvertMiles`/`screenConvertPounds`/`screenConvertWhPerMiles` (all equal to `ui8_units_type != 0`) or `screenConvertFarenheit` is true
- **THEN** items are converted as follows:

| Unit string | Condition | To display | Back on commit | Shown unit |
|---|---|---|---|---|
| "kph", "km" (strcasecmp) | `screenConvertMiles` | v×100/161 | v×161/100 | "mph", "mi" |
| "C" (strcmp) | `screenConvertFarenheit` | 32 + v×9/5 | (v×100)/180 − 32 | "F" |
| "kg" (strcmp) | `screenConvertPounds` | v×220/100 | v×100/220 | "lb" |
| "Wh/km" (strcasecmp in `getEditableNumber`) | `screenConvertWhPerMiles` | v×161/100 | v×100/161 | "Wh/mi" |

#### Scenario: Quirks
- **WHEN** values are converted and converted back
- **THEN** **Quirk:** the Fahrenheit reverse formula is not the inverse of the forward formula
- **AND** **Quirk:** `convertFromImperialIfNeeded()` compares the unit with "Kw/km" (typo), so the consumption branch never matches there
- **AND** **Quirk:** integer round trips can alter an unchanged value (for example 25 kph → 15 mph → 24 kph)
- **AND** the "Odometer", "A service distance" and "B service distance" hooks multiply the edited imperial value by 161/100 to store kilometres and are called BEFORE `setEditableNumber()`

_Source: `firmware/common/src/screen.c` `convertUnits()` (641), `convertToImperialIfNeeded()` (~680), `convertFromImperialIfNeeded()` (~699), `getUnits()` (~813)_

### Requirement: Conversion flags selection
The display SHALL recompute the unit-conversion flags on every configuration-screen update and after every configuration exit.

#### Scenario: set_conversions
- **WHEN** `configScreen.onPreUpdate` or `configExit()` calls `set_conversions()`
- **THEN** `screenConvertMiles = (ui8_units_type != 0)` and pounds and Wh/mile conversion copy it
- **AND** `screenConvertFarenheit` is false when `ui8_optional_ADC_function` is NOT_IN_USE or THROTTLE_CONTROL
- **AND** for TEMPERATURE_CONTROL it follows `ui8_screen_temperature`: AUTO (0) copies `screenConvertMiles` (source comment: FIXME), CELSIUS (1) false, FARENHEIT (2) true

_Source: `firmware/common/src/mainscreen.c` `set_conversions()` (718); `firmware/common/src/configscreen.c` `configScreen` (670), `configPreUpdate()` (663)_

### Requirement: Integer width handling
The display SHALL read a 1-byte item as `uint8_t`, a 2-byte item as `int16_t` and a 4-byte item as `int32_t` before editing.

#### Scenario: Signed reads
- **WHEN** a 16-bit item holds a value above 32767 (for example "Charge cycles" or "A service distance" up to their maxima)
- **THEN** **Quirk:** `getEditableNumber()` reads it as negative
- **AND** **Quirk:** enumeration items overlay `editEnum.options` and `number.units` in a union, so the unit-string comparisons on enumerations read pointer bytes; this is probably harmless but **[UNVERIFIED]**

_Source: `firmware/common/src/screen.c` `getEditableNumber()` (601); `firmware/common/include/screen.h` editable union (~336-346)_

### Requirement: One-shot action flags
The display SHALL act on the menu action flags once every 100 ms from `screen_clock()` and SHALL clear each flag after acting.

#### Scenario: Polling order
- **WHEN** `screen_clock()` runs (every 100 ms from `main_idle()`)
- **THEN** it executes, in order: `rt_processing_stop()`, `password_check()`, `copy_rt_to_ui_vars()`, `rt_processing_start()`, `lcd_main_screen()`, `clock_time()`, `auto_on_off_lights()` (860C variants only), `history_errors_reset()`, `DisplayResetToDefaults()`, `TripMemoriesReset()`, `BatterySOCReset()`, `SetDefaultWeight()`, `DisplayResetBluetoothPeers()` (empty on 860C), `batteryTotalWh()`, `batteryCurrent()`, then `screenUpdate()`

#### Scenario: Flag lifetime
- **WHEN** the configuration screen is entered or left
- **THEN** the action flag globals (`ui8_g_configuration_trip_a_reset`, `_trip_b_reset`, `_battery_soc_reset`, `_display_reset_to_defaults`, `_set_default_weight`) are NOT cleared
- **AND** a flag left at "yes" stays set until its handler acts; "Reset to defaults" additionally needs "Confirm reset"

_Source: `firmware/common/src/mainscreen.c` `screen_clock()` (866), `main_idle()` (~1789); `firmware/common/src/configscreen.c:634-640`_

### Requirement: Factory reset with confirmation
The display SHALL restore the compiled-in defaults only when both "Reset to defaults" and "Confirm reset" are "yes", preserving the odometer, total-Wh offset and service A/B settings.

#### Scenario: Reset executes
- **WHEN** `ui8_g_configuration_display_reset_to_defaults` and `ui_vars.ui8_confirm_default_reset` are both 1
- **THEN** `DisplayResetToDefaults()` saves the odometer, `ui32_wh_x10_total_offset`, service A/B distances and enable flags (`#ifndef SW102`), clears both flags and calls `eeprom_init_defaults()`
- **AND** on 860C `eeprom_init_defaults()` does `eeprom_write(ADDRESS_KEY, 0)` then `eeprom_init()`, which fails the KEY check and loads `m_eeprom_data_defaults` into RAM and `ui_vars`
- **AND** the saved odometer (ui and rt), `wh_x10_total_offset` and service values are restored, `ui32_wh_x10_total` is set to 0, the password-protected rt copies (`wheel_perimeter`, `assist_with_error`, street-mode hotkey/enabled, `wheel_max_speed`, street speed limit, throttle/cruise and street throttle/cruise) are re-synchronised and the power limits are recomputed from the div25 values ×25
- **AND** the password and all other settings return to defaults

#### Scenario: Confirm alone
- **WHEN** "Reset to defaults" is 0 and "Confirm reset" is 1
- **THEN** "Confirm reset" is cleared (`else if` branch)

#### Scenario: Flash state after reset
- **WHEN** the reset executes
- **THEN** the flash KEY is invalidated immediately, but the new defaults are written to flash only at the next EEPROM write (config exit or power off)
- **AND** **Quirk:** if power is lost before that write, the next boot sees no valid KEY and loads defaults anyway (old settings are lost, the preserved odometer included)

_Source: `firmware/common/src/mainscreen.c` `DisplayResetToDefaults()` (1815); `firmware/common/src/eeprom.c` `eeprom_init_defaults()` (1320)_

### Requirement: Password state machine
The display SHALL run a password state machine every 100 ms that is active only while the configuration screen is open and `ui8_password_enabled` is set.

#### Scenario: Inactive
- **WHEN** `ui8_configuration_flag` is 0 or `ui8_password_enabled` is 0
- **THEN** `ui16_entered_password` is forced to 0 and `ui8_confirm_password` to LOGOUT (0)

#### Scenario: States of "Confirm"
- **WHEN** `password_check()` runs with the password active
- **THEN** it acts on `ui8_confirm_password` (LOGOUT=0, LOGIN=1, WAIT=2, CHANGE=3):
  - LOGOUT: if wait/first_time/confirmed is set, all three are cleared and `entered_password` is set to 0; then if `entered_password != 0` the state becomes WAIT
  - WAIT: `wait_confirm_password` = 1
  - LOGIN: `entered == saved && password_changed` → confirmed = 1, wait = 0; `entered == 1000 && !password_changed` → first_time = 1, wait = 0; `entered != saved && (first_time || confirmed) && !wait` → WAIT; otherwise LOGOUT
  - CHANGE: if `entered != 1000 && (first_time || confirmed)` the saved password becomes `entered`, state LOGIN, wait = 0, first_time = 0, confirmed = 1, `password_changed` = 1; otherwise LOGOUT
- **AND** the first-use password is 1000 (`DEFAULT_VALUE_PASSWORD`); a new password of exactly 1000 is refused in CHANGE

_Source: `firmware/common/src/mainscreen.c` `password_check()` (2106); `firmware/common/include/eeprom.h` `DEFAULT_VALUE_PASSWORD*`_

### Requirement: Password reset
The display SHALL clear the stored password and disable password protection at the next boot when the "Reset" password flag was saved to EEPROM.

#### Scenario: Reset flag
- **WHEN** the user sets Bike → "Reset" to "yes"
- **THEN** `password_check()` keeps the flag for 100 ticks (10 s) and then clears it (counter reloads to 100 while the flag is 0)
- **AND** the flag (bit 6 of `bit_data_3`, value 64) is persisted only if the config screen is exited or the display powered off within that window

#### Scenario: Next boot
- **WHEN** `eeprom_init()` reaches `case EEPROM_VERSION` after migration
- **THEN** it sets `saved_password` = 1000 and clears the `password_enabled`, `password_changed` and `reset_password` bits (so password protection is DISABLED)
- **AND** the source comment says to turn off the display within 10 seconds and re-flash firmware

_Source: `firmware/common/src/mainscreen.c` `password_check()` (2106-2190); `firmware/common/src/eeprom.c:500-506`_

### Requirement: Bike-menu edit gating
The display SHALL apply Bike-menu edits to the runtime variables only when the password is confirmed, or password protection is off and was never set, or on the screen-init pass; otherwise it SHALL discard the edits.

#### Scenario: Access granted
- **WHEN** `(confirm_password && password_confirmed) || (!password_enabled && !password_changed) || ui8_g_screen_init_flag`
- **THEN** `copy_rt_to_ui_vars()` applies the Bike items ("Wheel circumference", "Assist with error", "Hotkey", "Street mode", "Enable at startup", Edit mode, "Max speed", "Max power", "Throttle", "Cruise") ui→rt, using `copy_street_to_bike()`/`copy_offroad_to_bike()` when Edit mode changes
- **AND** `ui8_g_screen_init_flag` (set by `screen_init()`) is then cleared

#### Scenario: Access denied
- **WHEN** the condition is false
- **THEN** the ui values are overwritten from rt (edit lost), Edit mode is forced to STREET in rt and ui, and `copy_street_to_bike()` runs

#### Scenario: Password-enable verification
- **WHEN** `ui8_password_changed` is set
- **THEN** `ui8_password_enabled` is forced to 1 in both ui and rt
- **AND** otherwise, if the user disables it while `first_time` is 0, it is re-enabled (1); else rt takes the ui value

_Source: `firmware/common/src/state.c` `copy_rt_to_ui_vars()` (1056-1150); `firmware/common/src/screen.c` `screen_init()` (2489)_

### Requirement: Street and off-road edit mode mapping
The display SHALL route the Bike items "Max speed", "Max power", "Throttle" and "Cruise" to street-mode or off-road variables depending on the "Edit mode" item.

#### Scenario: Mapping
- **WHEN** Edit mode = STREET (1)
- **THEN** "Max speed" is clamped to `wheel_max_speed` and stored in `street_mode_speed_limit`, "Max power" is clamped to `motor_power_limit` and stored in `street_mode_power_limit`, and "Throttle"/"Cruise" are clamped to the off-road `throttle_feature_enabled`/`cruise_feature_enabled` and stored in `street_mode_throttle_enabled`/`street_mode_cruise_enabled`
- **WHEN** Edit mode = OFFROAD (0)
- **THEN** the items write `wheel_max_speed`, `motor_power_limit`, `throttle_feature_enabled` and `cruise_feature_enabled`, and throttle/cruise are raised to at least the street values
- **AND** Edit mode is forced to STREET at screen init, at config entry and whenever access is denied

#### Scenario: Derived values
- **WHEN** values are copied
- **THEN** `wheel_max_speed_x10 = wheel_max_speed*10`, `motor_power_limit_div25 = limit/25`, `street_mode_power_limit_div25` likewise, and "Max motor power" (Motor menu) is the street limit when `rt.street_mode_enabled` else `motor_power_limit`

_Source: `firmware/common/src/state.c` `copy_rt_to_ui_vars()` (1080-1165), `copy_street_to_bike()` (1735), `copy_offroad_to_bike()` (1746)_

### Requirement: Immediate application of non-protected edits
The display SHALL copy every non-Bike configuration value from `ui_vars` to `rt_vars` on each 100 ms pass, so an edit takes effect in RAM immediately after commit.

#### Scenario: RAM versus motor
- **WHEN** an item such as "Motor acceleration" is committed
- **THEN** the value reaches `rt_vars` on the next `copy_rt_to_ui_vars()` pass
- **AND** the motor only receives it with the next configuration frame, sent after the configuration screen is exited (see "Motor reconfiguration after exit" and `display-motor-uart-protocol`)

_Source: `firmware/common/src/state.c` `copy_rt_to_ui_vars()` (973-1330)_

### Requirement: Coast-brake safety interlock
The display SHALL switch off the walk-assist, startup-assist, throttle and cruise features when "Coast brake" is turned on.

#### Scenario: Coast brake enabled
- **WHEN** `ui.coast_brake_enable` is 1 and `rt.coast_brake_enable` is 0 (the tick on which it is switched on)
- **THEN** `ui8_walk_assist_feature_enabled`, `ui8_startup_assist_feature_enabled`, `ui8_throttle_feature_enabled` and `ui8_cruise_feature_enabled` are set to 0
- **AND** `rt.coast_brake_enable` then takes the ui value, so the interlock fires once per activation and the user may re-enable those features afterwards

_Source: `firmware/common/src/state.c` `copy_rt_to_ui_vars()` (1022-1029)_

### Requirement: Throttle/Temperature limit aliasing
The display SHALL let the two "Throttle/Temperature" limit items ("Min limit", "Max limit") edit the motor-temperature limits or the throttle ADC limits depending on the selected "Feature".

#### Scenario: Function change
- **WHEN** `rt.optional_ADC_function != ui.optional_ADC_function`
- **THEN** the ui min/max are reloaded: NOT_IN_USE → 0/0; TEMPERATURE_CONTROL → `motor_temperature_min/max_limit_value` (defaults 65/85); THROTTLE_CONTROL → `adc_throttle_min/max_value` (defaults 47/176)

#### Scenario: Value change
- **WHEN** the function is active and rt min/max differ from the ui min/max
- **THEN** the ui value is written back to the per-function variable (temperature → `motor_temperature_*_limit_value`; throttle → `adc_throttle_*_value`) and all are copied ui→rt
- **AND** at boot the alias is initialised from the per-function variable according to the saved function (default case NOT_IN_USE → 0/0)

#### Scenario: Unit quirk
- **WHEN** THROTTLE_CONTROL is selected
- **THEN** **Quirk:** the items still carry the unit "C" but `screenConvertFarenheit` is false for throttle, so no conversion is applied and raw ADC values are shown

_Source: `firmware/common/src/state.c` `copy_rt_to_ui_vars()` (1190-1240); `firmware/common/src/eeprom.c:684-706`; `firmware/common/src/mainscreen.c` `set_conversions()` (718)_

### Requirement: Startup assist with error override
The display SHALL replace a startup-assist mode of SEMI or higher by MANUAL in the runtime copy while "Assist with error" is enabled.

#### Scenario: Assist with error
- **WHEN** `rt.assist_with_error_enabled` is 1 and `ui_vars.ui8_startup_assist_feature_enabled >= SEMI_STARTUP`
- **THEN** `rt.startup_assist_feature_enabled` = MANUAL_STARTUP (1)
- **AND** otherwise rt takes the ui value; the ui (menu) value is not modified

_Source: `firmware/common/src/state.c` `copy_rt_to_ui_vars()` (1279-1288)_

### Requirement: Motor deceleration 100 fast stop
The display SHALL set the pedal-cadence fast-stop flag when "Motor deceleration" is exactly 100.

#### Scenario: Deceleration adjustment
- **WHEN** `rt.motor_deceleration_adjustment == 100`
- **THEN** `ui8_pedal_cadence_fast_stop` is 1 (else 0) and is copied to rt
- **AND** what the motor does with it is **[UNVERIFIED]** from display code (see `display-motor-uart-protocol`)

_Source: `firmware/common/src/state.c` `copy_rt_to_ui_vars()` (1290-1296)_

### Requirement: Torque sensor calibration derivations
The display SHALL derive "ADC torque step calc" and the adjustment offsets from the Torque sensor items depending on "Calibration".

#### Scenario: Calibration disabled
- **WHEN** `ui8_torque_sensor_calibration_feature_enabled` is 0
- **THEN** `step_calc_x100 = ((weight*1670)/(adc_with_weight − adc_offset) + 5)/10`, `ui8_adc_torque_calibration_offset` = 6 (`ADC_TORQUE_SENSOR_CALIBRATION_OFFSET`), `ui8_adc_torque_middle_offset_adj` = 20 (`ADC_TORQUE_SENSOR_MIDDLE_OFFSET_ADJ`) and `rt.offset_adj = ui.offset_adj`

#### Scenario: Calibration enabled
- **WHEN** it is 1
- **THEN** `step_calc_x100` uses `ADC_TORQUE_SENSOR_RANGE_TARGET` (160) and the range `adc_pedal_torque_max − adc_pedal_torque_offset`, and calibration offset, middle offset adj and `rt.offset_adj` are scaled by `range/ADC_TORQUE_SENSOR_RANGE_TARGET` (+1)
- **AND** `prepare_torque_sensor_calibration_table()` is run at boot and at config exit

#### Scenario: Assist without pedal gating
- **WHEN** `rt.offset_adj <= (middle_offset_adj − calibration_offset)`
- **THEN** `rt.motor_assistance_startup_without_pedal_rotation` is forced to 0, otherwise it takes the ui value
- **AND** **Quirk:** an earlier block (state.c:1267-1275) forces the same runtime flag to 0 while `rt.extended_boost_enabled` is set, but this later assignment (state.c:1339-1348) overwrites it with the ui value whenever the offset condition is false, so the extended-boost forcing has no lasting effect within one pass

_Source: `firmware/common/src/state.c` `copy_rt_to_ui_vars()` (1267-1348), `prepare_torque_sensor_calibration_table()` (1590); `firmware/common/include/state.h:7-14`_

### Requirement: Save and housekeeping on configuration exit
The display SHALL run `configExit()` when the configuration screen is left, saving all settings to EEPROM.

#### Scenario: configExit sequence
- **WHEN** the configuration screen's `onExit` runs
- **THEN** in order: `prepare_torque_sensor_calibration_table()`, `eeprom_write_variables()`, `set_conversions()`, `update_battery_power_usage_label()`, and if `g_motor_init_state == MOTOR_INIT_READY` it is set to `MOTOR_INIT_SET_CONFIGURATIONS`

#### Scenario: Screen entry setup
- **WHEN** the configuration screen is shown
- **THEN** `configScreenOnEnter()` sets the editable label, value and units fonts to `CONFIGURATIONS_TEXT_FONT`
- **AND** `configPreUpdate()` calls `set_conversions()` on every update

_Source: `firmware/common/src/configscreen.c` `configExit()` (649-661), `configScreenOnEnter()` (642), `configPreUpdate()` (663), `configScreen` (670)_

### Requirement: Motor reconfiguration after exit
The display SHALL re-send the motor configuration after the configuration screen is left, by moving the motor init state machine to `MOTOR_INIT_SET_CONFIGURATIONS`.

#### Scenario: Reconfiguration
- **WHEN** `motor_init()` (driven every 100 ms from `rt_processing`) sees `MOTOR_INIT_SET_CONFIGURATIONS`
- **THEN** it transmits the configuration frame and waits for `MOTOR_INIT_STATUS_INIT_OK`, returning to READY on success
- **AND** a timeout counter of 500 ticks ends in `MOTOR_INIT_ERROR_SET_CONFIGURATIONS`
- **AND** which `ui_vars` map to which motor fields is defined in `display-motor-uart-protocol`, not here

#### Scenario: Motor firmware check
- **WHEN** the state machine passes `MOTOR_INIT_GOT_MOTOR_FIRMWARE_VERSION`
- **THEN** major and minor must equal `atoi(TSDZ2_FIRMWARE_MAJOR/MINOR)` and `atoi(TSDZ2_FIRMWARE_PATCH) >= 43` (compile-time constant compared, not the received patch), else `MOTOR_INIT_ERROR_FIRMWARE_VERSION`
- **AND** 860C variants set the simulation flag to 0 (no motor simulation); 850C simulates when battery voltage < `MIN_VOLTAGE_10X`

_Source: `firmware/common/src/state.c` `motor_init()` (1596), `rt_processing()` (1562); `firmware/common/src/configscreen.c:657-659`_

### Requirement: EEPROM write triggers
The display SHALL write the settings to flash only on configuration exit and on power off, with no periodic save.

#### Scenario: Write paths
- **WHEN** the configuration screen is left
- **THEN** `configExit()` calls `eeprom_write_variables()`
- **WHEN** `lcd_power_off()` runs (long ON/OFF press via `appwide_onpress()`, or auto power-off via `automatic_power_off_management()`)
- **THEN** it first sets `ui_vars.ui32_wh_x10_offset = ui32_wh_x10`, calls `eeprom_write_variables()`, blanks the screen, sets backlight 0 and powers the system off

#### Scenario: Not saved
- **WHEN** power is removed without one of these paths (for example battery disconnected)
- **THEN** nothing is saved; changes since the last write are lost
- **AND** **Not active:** `power_off_management()` in `lcd.c` is never called

_Source: `firmware/860C_850C/src/lcd.c` `lcd_power_off()` (92), `power_off_management()` (59); `firmware/common/src/eeprom.c` `eeprom_write_variables()` (990, `flash_write_words` 1317); `firmware/common/src/mainscreen.c:1710`; `firmware/common/src/state.c:1369`_

### Requirement: Automatic power off
The display SHALL power off after "Auto power off" minutes of inactivity, with 0 meaning disabled.

#### Scenario: Inactivity counter
- **WHEN** `automatic_power_off_management()` runs (every 100 ms from `main_idle()`)
- **THEN** the counter resets if wheel speed > 0, battery current > 0, braking, or any button event occurred
- **AND** otherwise it counts up and at `minutes*10*60` ticks calls `lcd_power_off(1)`
- **AND** with `ui8_lcd_power_off_time_minutes` = 0 the function disables itself and resets the counter

_Source: `firmware/common/src/state.c` `automatic_power_off_management()` (1352, `lcd_power_off` 1369); `firmware/common/src/mainscreen.c` `main_idle()` (~1789)_

### Requirement: EEPROM flash layer
The display SHALL emulate the EEPROM in two 2 KB flash pages with a magic key and a write counter, writing alternately to the other page on each save.

#### Scenario: Layout
- **WHEN** the EEPROM is accessed on 860C/850C
- **THEN** page 0 is at 0x0807F000 and page 1 at 0x0807F800 (`EEPROM_START_ADDRESS_PAGE_0/1`), each byte is stored in a 16-bit half-word (address×2), `EEPROM_PAGE_KEY_ADDRESS` is 1023 (value `EEPROM_MAGIC_KEY` 0x5a) and `EEPROM_PAGE_WRITE_ID_ADDRESS` is 1022
- **AND** `ADDRESS_KEY` = 0 holds `KEY` = 7 and the data array starts at address 1

#### Scenario: Page selection
- **WHEN** `find_valid_page()` runs from every read
- **THEN** if neither page has the magic key, page 0 is erased and magic + write ID 1 are written; if both have it, page 1 is chosen only if its write ID is strictly greater than page 0's, else page 0; otherwise the page with the magic is used
- **AND** `flash_read_words()` returns false if `eeprom_read(ADDRESS_KEY) != KEY`

#### Scenario: Write sequence
- **WHEN** `flash_write_words()` writes
- **THEN** it toggles to the other page, erases it, writes the data array, then the KEY, then the magic key, then the write ID (previous page's ID + 1 as `uint8_t`), and always returns true (individual write failures are ignored)
- **AND** a power loss mid-write leaves the new page without magic, so the previous intact page is used
- **AND** write-ID wraparound 255→0 and whether `sizeof(eeprom_data_t)` fits the 1022-byte data area are **[UNVERIFIED]** (a `FIXME` in `eeprom.h` notes the struct is not 32-bit aligned)

_Source: `firmware/860C_850C/src/eeprom-hw.c` (lines 15-20, `find_valid_page` 35-69, `flash_read_words` 73, `flash_write_words` 105-125, `eeprom_read` ~127); `firmware/common/include/eeprom_hw.h`_

### Requirement: EEPROM load and invalid content
The display SHALL load the compiled-in defaults when the stored EEPROM is blank, has a wrong KEY, is older than the minimum compatible version or newer than the firmware version.

#### Scenario: Defaults taken
- **WHEN** `eeprom_init()` (called from `main()` before `rtc_init`/`lcd_init`/`screen_init`) finds `flash_read_words()` false, `eeprom_version < EEPROM_MIN_COMPAT_VERSION` (0x40) or `> EEPROM_VERSION` (0x52)
- **THEN** `m_eeprom_data` = `m_eeprom_data_defaults` (nothing is written to flash until the next save)

#### Scenario: Accepted versions
- **WHEN** the stored version is 0x40-0x52
- **THEN** it is kept and migrated (see "EEPROM version migration"), then `eeprom_init_variables()`, `set_conversions()` and `prepare_torque_sensor_calibration_table()` run
- **AND** there is no range validation or clamping on load except the version checks and the "Light hysteresis %" check (stored value 0 or >20 becomes 10)

_Source: `firmware/common/src/eeprom.c` `eeprom_init()` (358-530), `eeprom_init_variables()` (534; hysteresis check 899-902); `firmware/common/include/eeprom.h:18-26`; `firmware/860C_850C/src/main.c` (~54)_

### Requirement: EEPROM version migration
The display SHALL migrate an older accepted EEPROM image by falling through a version switch that fills fields added in each newer version with defaults.

#### Scenario: Version chain
- **WHEN** an image of version 0x40..0x51 is loaded
- **THEN** versions chain 0x40 → 0x41 → 0x42 → 0x43 → 0x44 → 0x50 → 0x51 → 0x52 and the version is finally set to `EEPROM_VERSION` 0x52 (`default:` case)
- **AND** per step the defaults filled are: 0x40 `screen_temperature`, torque offset/range adj, voltage-calibrate percent, SOC calculation, SOC auto reset, torque step adv, angle adj index; 0x41 `wh_x10_total_offset`, service A/B, temperature sensor type; 0x42 speed/power-limit migration, throttle/cruise defaults, password defaults; 0x43 smooth-start bit cleared, light-sensor defaults; 0x44 smooth start = 1, eMTB based on power = 1, cadence and eMTB factors; 0x50 startup assist level/mode, trip A/B auto-reset, last errors, overcurrent delay, error times, RTC, efficiency thresholds and graphs; 0x51 SOC text array, average Wh, throttle min/max, startup assist, torque-modes bits, extended boost, reference voltage
- **AND** `eeprom.h` states that compatible changes append fields (old images read them as 0xff) and incompatible changes bump `EEPROM_MIN_COMPAT_VERSION` so settings are discarded
- **AND** the struct carries version markers `// EEPROM_0x51_VERSION` (eeprom.h:218) and `// EEPROM_0x52_VERSION` (eeprom.h:232) above the fields appended in those versions

#### Scenario: Password check at the last step
- **WHEN** the switch reaches `case EEPROM_VERSION`
- **THEN** the password-reset flag handling described in "Password reset" runs for every accepted version
- **AND** **Not active:** a commented-out block (~512-522) shows an old backlight-default migration

_Source: `firmware/common/src/eeprom.c` `eeprom_init()` switch (373-509); `firmware/common/include/eeprom.h:18-26`, `:218`, `:232`_

### Requirement: Packed boolean settings
The display SHALL store 24 boolean settings in three packed bytes of the EEPROM image.

#### Scenario: Bit layout
- **WHEN** settings are written or read
- **THEN** the bits are:

| Byte | b0 | b1 | b2 | b3 | b4 | b5 | b6 | b7 |
|---|---|---|---|---|---|---|---|---|
| `bit_data_1` | `units_type` | `motor_type` | `coast_brake_enable` | `assist_without_pedal` | `startup_boost_feature` | `smooth_start` | `light_sensor_enabled` (860C variants) | `walk_assist_feature` |
| `bit_data_2` | `buttons_invert` | `torque_cal_feature` | `assist_with_error` | `street_mode_function_enabled` | `street_mode_enabled` | `street_mode_enabled_on_startup` | `eMTB_based_on_power` | `street_mode_hotkey` |
| `bit_data_3` | `password_enabled` | `lights_enabled` | `field_weakening` | `torque_modes_based_on_power` | `extended_boost` | `brake_input` | `reset_password` | `password_changed` |

_Source: `firmware/common/src/eeprom.c` `eeprom_init_variables()` (534), `eeprom_write_variables()` (990-1030); `firmware/common/include/eeprom.h` `DEFAULT_BIT_DATA_*`_

### Requirement: Load-time special handling
The display SHALL apply special rules when converting the EEPROM image into `ui_vars` and `rt_vars`.

#### Scenario: Startup rules
- **WHEN** `eeprom_init_variables()` runs
- **THEN** if `street_mode_enabled_on_startup` is set, `street_mode_enabled` is 1 regardless of the saved value (line 571)
- **AND** `riding_mode` = saved riding mode if "Start riding mode" is 0 (last), else the startup mode; likewise `assist_level` with "Start assist level" (lines 600-618)
- **AND** `motor_power_limit` and `street_mode_power_limit` = div25 value ×25
- **AND** odometer, trip distances and service distances are loaded into `rt_vars`, and `g_showNextScreenIndex` from `showNextScreenIndex` (line 881)

_Source: `firmware/common/src/eeprom.c` `eeprom_init_variables()` (534-990)_

### Requirement: Saved and not saved settings
The display SHALL persist all `ui_vars` items of the menus except the runtime-only ones, plus shutdown state.

#### Scenario: Extra data saved at write time
- **WHEN** `eeprom_write_variables()` runs
- **THEN** it also stores `ui32_seconds_at_shutdown` = `RTC_GetCounter()`, `ui32_wh_x10_total_offset` = `ui32_wh_x10_total`, trip A/B Wh offsets, trip A/B last-update times (`RTC_total_seconds` if `ui8_trip_started`, else previous), legacy `ui8_target_max_battery_power_div25`, `showNextScreenIndex` (from `g_showNextScreenPreviousIndex`), `field_selectors` and `graphs_field_selectors`
- **AND** last `ui8_assist_level`/`ui8_riding_mode` and `ui16_saved_password` are stored

#### Scenario: Not persisted
- **WHEN** the display restarts
- **THEN** these are not restored from flash: `ui16_entered_password`, `ui8_confirm_password`, all action flags, clock hours/minutes (the RTC is separate), `ui16_battery_charge_cycles_x10` (derived from Wh totals), and `ui32_wh_x10` (only its offset is stored)

_Source: `firmware/common/src/eeprom.c` `eeprom_write_variables()` (990-1317)_

### Requirement: Trip memories menu
The display SHALL provide the "Trip memories" submenu with six items for trip A/B auto-reset and manual reset.

#### Scenario: Items
- **WHEN** "Trip memories" is opened
- **THEN** the items are:

| # | Title | Variable | Type / range | Default |
|---|---|---|---|---|
| 1 | "A auto reset" | `ui8_trip_a_auto_reset` | enum "disable","enable" | 0 |
| 2 | "A auto reset hours" | `ui16_trip_a_auto_reset_hours` | "hrs", 0-999, step 1 | 12 |
| 3 | "B auto reset" | `ui8_trip_b_auto_reset` | enum "disable","enable" | 0 |
| 4 | "B auto reset hours" | `ui16_trip_b_auto_reset_hours` | "hrs", 0-999, step 1 | 0 |
| 5 | "Reset trip A" | `ui8_g_configuration_trip_a_reset` | enum "no","yes" (action) | — |
| 6 | "Reset trip B" | `ui8_g_configuration_trip_b_reset` | enum "no","yes" (action) | — |

#### Scenario: Auto-reset semantics
- **WHEN** auto reset is enabled and hours is non-zero
- **THEN** on the first pass after boot trip A (or B) is cleared if `RTC_total_seconds − trip_X_last_update_time >= hours*3600`
- **WHEN** auto reset is enabled and hours is 0
- **THEN** the trip reset flag is set when battery voltage exceeds "Reset at voltage" (`state.c:885-903`, "reset at fully charged battery")

#### Scenario: Manual reset
- **WHEN** "Reset trip A/B" is "yes" and editing stops
- **THEN** `TripMemoriesReset()` clears the flag, the rt trip distance, ui trip time, average speed and max speed, sets `ui32_wh_x10_trip_X_offset = 0` and `ui32_wh_x10_reset_trip_X = ui32_wh_x10_since_power_on`

_Source: `firmware/common/src/configscreen.c` `tripMenus` (8); `firmware/common/src/mainscreen.c` `TripMemoriesReset()` (1862); `firmware/common/src/state.c:805-833, 885-903`; `firmware/common/include/eeprom.h` `DEFAULT_VALUE_TRIP_*`_

### Requirement: Bike menu
The display SHALL provide the "Bike" submenu with 14 items for wheel, street/off-road limits and the password.

#### Scenario: Items
- **WHEN** "Bike" is opened
- **THEN** the items are:

| # | Title | Variable | Type / range | Default |
|---|---|---|---|---|
| 1 | "Wheel circumference" | `ui16_wheel_perimeter` | "mm", 750-3000, step 10 | 2100 |
| 2 | "Assist with error" | `ui8_assist_with_error_enabled` | enum "no","yes" | 0 |
| 3 | "Hotkey" | `ui8_street_mode_hotkey_enabled` | enum "disable","enable" | 0 |
| 4 | "Street mode" | `ui8_street_mode_enabled` | enum "disable","enable" | 1 |
| 5 | "Enable at startup" | `ui8_street_mode_enabled_on_startup` | enum "no","yes" | 1 |
| 6 | "Edit mode" | `ui8_offroad_or_street_edit_mode` | enum "offroad"(0),"street"(1) | forced STREET |
| 7 | "Max speed" | `ui8_offroad_or_street_max_speed` | "kph", 1-99, step 1, `hide_fraction` | street 25; offroad 25 |
| 8 | "Max power" | `ui16_offroad_or_street_max_power` | "watts", 25-1500, step 25, `hide_fraction` | street 500; offroad 500 |
| 9 | "Throttle" | `ui8_offroad_or_street_throttle_enabled` | enum "disable","pedaling","6km/h only","6km/h & ped","unconditional" (0-4) | 0 |
| 10 | "Cruise" | `ui8_offroad_or_street_cruise_enabled` | enum "disable","pedaling","w/o pedaling" (0-2) | 0 |
| 11 | "Password enable" | `ui8_password_enabled` | enum "no","yes" | 1 |
| 12 | "Password" | `ui16_entered_password` | "", 1000-9999, step 1 | runtime only (saved default 1000) |
| 13 | "Confirm" | `ui8_confirm_password` | enum "logout","login","wait","change" (0-3) | runtime only |
| 14 | "Reset" | `ui8_reset_password` | enum "no","yes" | 0 |

#### Scenario: Notes
- **WHEN** the defaults are read from the table
- **THEN** street/off-road maxima come from `DEFAULT_STREET_MODE_SPEED_LIMIT` 25 / `DEFAULT_VALUE_WHEEL_MAX_SPEED` 25 and power limits from div25 = 20 (×25 = 500 W); the street-mode function enable (`DEFAULT_STREET_MODE_FUNCTION_ENABLE` 1) has no menu item
- **AND** enumeration constants: throttle DISABLED 0, PEDALING 1, 6KM_H_ONLY 2, 6KM_H_AND_PEDALING 3, UNCONDITIONAL 4; cruise DISABLED 0, PEDALING 1, WITHOUT_PEDALING 2
- **AND** the meaning of each limit for the motor is not stated in display code **[UNVERIFIED]**

_Source: `firmware/common/src/configscreen.c` `bikeMenus` (23); `firmware/common/include/eeprom.h` defaults; `firmware/common/src/state.c` `copy_rt_to_ui_vars()` (1056-1165)_

### Requirement: Battery menu
The display SHALL provide the "Battery" submenu with 8 items for pack limits, calibration and estimates.

#### Scenario: Items
- **WHEN** "Battery" is opened
- **THEN** the items are:

| # | Title | Variable | Type / range | Default |
|---|---|---|---|---|
| 1 | "Max current" | `ui8_battery_max_current` | "amps", 1-26 | 16 |
| 2 | "Low cut-off" | `ui16_battery_low_voltage_cut_off_x10` | "volts", 160-630, div 1 | 420 (42.0 V) |
| 3 | "Voltage cal %" | `ui16_battery_voltage_calibrate_percent_x10` | unit "volts" (no conversion), 950-1050, div 1 | 1000 (100.0) |
| 4 | "Resistance" | `ui16_battery_pack_resistance_x1000` | "mohm", 0-1000 | 240 |
| 5 | "Voltage est" | `ui16_battery_voltage_soc_x10` | read-only, "volts", div 1 | — |
| 6 | "Resistance est" | `ui16_battery_pack_resistance_estimated_x1000` | read-only, "mohm" | — |
| 7 | "Power loss est" | `ui16_battery_power_loss` | read-only, "watts" | — |
| 8 | "Charge cycles" | `ui16_battery_charge_cycles_x10` | "", 0-`UINT16_MAX`, div 1, step 1, hook `onSetConfigurationChargeCycles` | derived |

#### Scenario: Charge cycles hook
- **WHEN** "Charge cycles" is committed
- **THEN** `rt.ui16_battery_charge_cycles_x10 = v`, `ui.ui32_wh_x10_total = 0` and `ui.ui32_wh_x10_total_offset = cycles_x10 * (rt.ui32_wh_x10_100_percent/10)`; the offset is what gets persisted

_Source: `firmware/common/src/configscreen.c` `batteryMenus` (55); `firmware/common/src/mainscreen.c` `onSetConfigurationChargeCycles()` (2042)_

### Requirement: SOC menu
The display SHALL provide the "SOC" submenu with 12 items for battery state-of-charge display and calculation.

#### Scenario: Items
- **WHEN** "SOC" is opened
- **THEN** the items are:

| # | Title | Variable | Type / range | Default |
|---|---|---|---|---|
| 1 | "Text 1" | `ui8_battery_soc_enable_array[0]` | enum "disable","SOC %","volts","distance" | 1 |
| 2 | "Text 2" | `ui8_battery_soc_enable_array[1]` | same | 3 |
| 3 | "Text 3" | `ui8_battery_soc_enable_array[2]` | same | 2 |
| 4 | "Calculation" | `ui8_battery_soc_percent_calculation` | enum "auto","Wh","volts" | 0 |
| 5 | "Reset at voltage" | `ui16_battery_voltage_reset_wh_counter_x10` | "volts", 160-680, div 1 | 574 (57.4 V) |
| 6 | "Battery total Wh" | `ui32_wh_x10_100_percent` | "whr", 0-29990, div 1, step 100 | 5000 (500.0 Wh) |
| 7 | "Used Wh" | `ui32_wh_x10` | "whr", 0-99900, div 1, step 10, hook `onSetConfigurationBatterySOCUsedWh` | offset 0 |
| 8 | "Manual reset" | `ui8_g_configuration_battery_soc_reset` | enum "no","yes" (action) | — |
| 9 | "Auto reset %" | `ui8_battery_soc_auto_reset` | "", 0-100 | 15 |
| 10 | "Distance for avg Wh" | `ui8_distance_for_avg_Wh_calc` | "km", 10-250, div 1, step 10 | 100 (10.0 km) |
| 11 | "Percentage of avg Wh" | `ui8_Wh_avg_percentage` | "", 0-100 | 50 |
| 12 | "Wh/unit distance" | `ui16_Wh_for_unit_distance` | "Wh/km" (shown Wh/mi when imperial), 100-2000, div 2, step 10 | 500 (5.00) |

#### Scenario: Hooks and reset
- **WHEN** "Used Wh" is committed
- **THEN** `reset_wh()` runs and `ui_vars.ui32_wh_x10_offset = v`
- **WHEN** "Manual reset" is "yes" and editing stops
- **THEN** `BatterySOCReset()` acts only if `ui16_battery_voltage_soc_x10 < ui16_battery_voltage_reset_wh_counter_x10`: it calls `reset_wh()`, recomputes `ui8_battery_soc_index` and `ui32_wh_x10_offset` from the `ui8_battery_soc_used[]` table, zeroes `ui32_wh_x10_total_offset` and `rt.ui16_battery_charge_cycles_x10` when `rt.ui32_wh_x10_100_percent` is 0, and resets trip A/B Wh offsets
- **AND** regardless of that condition it sets `ui16_battery_energy_avg_Wh_calc_x100 = ui16_Wh_for_unit_distance` and clears the flag

#### Scenario: Runtime copy rules
- **WHEN** `copy_rt_to_ui_vars()` runs
- **THEN** `ui32_wh_x10_100_percent` and `ui32_wh_x10_offset` are copied ui→rt every pass, and `ui8_distance_for_avg_Wh_calc` only when changed (on change `ui32_battery_energy_avg_cumulative_x100 = avg_Wh_calc_x100 * distance`)
- **AND** the text-field semantics ("Text 1..3") are defined by `screens-navigation`/`configurable-fields`

#### Scenario: Unused hook
- **WHEN** the menu edits "Battery total Wh"
- **THEN** it edits `ui32_wh_x10_100_percent` directly; `onSetConfigurationBatteryTotalWh()` (1810) and `batteryTotalWh()` (1805) only maintain the unused global `ui32_g_configuration_wh_100_percent`
- **AND** **Not active:** `onSetConfigurationBatteryTotalWh` is not referenced by the 860C menu

_Source: `firmware/common/src/configscreen.c` `batterySOCMenus` (78); `firmware/common/src/mainscreen.c` `BatterySOCReset()` (1892), `onSetConfigurationBatterySOCUsedWh()` (2101); `firmware/common/src/state.c` (1040-1050)_

### Requirement: Motor menu
The display SHALL provide the "Motor" submenu with 7 items for motor type and drive tuning.

#### Scenario: Items
- **WHEN** "Motor" is opened
- **THEN** the items are:

| # | Title | Variable | Type / range | Default |
|---|---|---|---|---|
| 1 | "Motor voltage" | `ui8_motor_type` | enum "48V","36V" | 0 |
| 2 | "Max motor power" | `ui16_max_motor_power` | read-only, "watts" | street power limit if `rt.street_mode_enabled`, else `motor_power_limit` |
| 3 | "Motor acceleration" | `ui8_motor_acceleration_adjustment` | "%", 0-100 | 5 |
| 4 | "Motor deceleration" | `ui8_motor_deceleration_adjustment` | "%", 0-100 | 5 |
| 5 | "Field weakening" | `ui8_field_weakening_feature_enabled` | enum "disable","enable" | 1 |
| 6 | "Overcurrent delay" | `ui8_battery_overcurrent_delay` | enum "disable","1","2","3","4","5" (0-5) | 2 |
| 7 | "PWM frequency" | `ui8_pwm_frequency` | read-only, "kHz" | — |

- The unit of "Overcurrent delay" steps is commented as ×25 ms in `eeprom.h` (`DEFAULT_VALUE_BATTERY_OVERCURRENT_DELAY`); the semantics are motor-side **[UNVERIFIED]**

_Source: `firmware/common/src/configscreen.c` `motorMenus` (109); `firmware/common/include/eeprom.h` defaults_

### Requirement: Torque sensor menu
The display SHALL provide the "Torque sensor" submenu with 16 items for the pedal torque sensor, coast brake and calibration.

#### Scenario: Items
- **WHEN** "Torque sensor" is opened (860C layout)
- **THEN** the items are:

| # | Title | Variable | Type / range | Default |
|---|---|---|---|---|
| 1 | "Assist w/o pedal" | `ui8_motor_assistance_startup_without_pedal_rotation` | enum "disable","enable" | 0 |
| 2 | "Torque ADC threshold" | `ui8_torque_sensor_adc_threshold` | 0-100 | 20 |
| 3 | "Coast brake" | `ui8_coast_brake_enable` | enum "disable","enable" | 0 |
| 4 | "Coast brake ADC" | `ui8_coast_brake_adc` | 5-50 | 15 |
| 5 | "Calibration" | `ui8_torque_sensor_calibration_feature_enabled` | enum "disable","enable" | 0 |
| 6 | "Torque adc step" | `ui8_pedal_torque_per_10_bit_ADC_step_x100` | 20-120 | 67 |
| 7 | "Torque adc step adv" | `ui8_pedal_torque_per_10_bit_ADC_step_adv_x100` | 20-50 | 34 |
| 8 | "Torque offset adj" | `ui8_adc_pedal_torque_offset_adj` | 0-34 | 20 |
| 9 | "Torque range adj" | `ui8_adc_pedal_torque_range_adj` | 0-40 | 20 |
| 10 | "Torque angle adj" | `ui8_adc_pedal_torque_angle_adj_index` | 0-40 | 20 |
| 11 | "Torque adc offset" | `ui16_adc_pedal_torque_offset` | 0-300 | 150 |
| 12 | "Torque adc max" | `ui16_adc_pedal_torque_max` | 0-500 | 300 |
| 13 | "Weight on pedal" | `ui8_weight_on_pedal` | "kg" (shown lb when imperial), 20-80 | 24 |
| 14 | "Torque adc on weight" | `ui16_adc_pedal_torque_with_weight` | 100-500 | 250 |
| 15 | "ADC torque step calc" | `ui8_pedal_torque_ADC_step_calc_x100` | read-only, "" | computed |
| 16 | "Default weight" | `ui8_g_configuration_set_default_weight` | enum "no","yes" (action) | — |

#### Scenario: Default weight action
- **WHEN** "Default weight" is "yes" and editing stops
- **THEN** `SetDefaultWeight()` sets `weight_on_pedal` = `WEIGHT_ON_PEDAL_FOR_STEP_CALIBRATION` (24) and `adc_pedal_torque_with_weight = offset + (max − offset) * PERCENT_TORQUE_SENSOR_RANGE_WITH_WEIGHT(75) / 100`, then clears the flag
- **AND** the formulas for "ADC torque step calc" are in "Torque sensor calibration derivations"

_Source: `firmware/common/src/configscreen.c` `torqueSensorMenus` (131); `firmware/common/src/mainscreen.c` `SetDefaultWeight()` (1925); `firmware/common/include/state.h:7-14`_

### Requirement: Assist level menu
The display SHALL provide the "Assist level" submenu with 9 entries for assist level count, startup choices and per-mode factors.

#### Scenario: Items
- **WHEN** "Assist level" is opened
- **THEN** the entries are:

| # | Title | Variable | Type / range | Default |
|---|---|---|---|---|
| 1 | "Num assist levels" | `ui8_number_of_assist_levels` | 1-9 | 9 |
| 2 | "Start assist level" | `ui8_startup_assist_level` | enum "last","1".."9" (0-9) | 0 (last) |
| 3 | "Start riding mode" | `ui8_startup_ridimg_mode` | enum "last","power","torque","cadence","emtb","hybrid" (0-5) | 1 (power) |
| 4 | "Power assist" | submenu | see next requirement | — |
| 5 | "Torque assist" | submenu | see next requirement | — |
| 6 | "Cadence assist" | submenu | see next requirement | — |
| 7 | "eMTB assist" | submenu | see next requirement | — |
| 8 | "Torque modes on" | `ui8_torque_modes_based_on_power` | enum "current","power" | 0 |
| 9 | "Ref.voltage" | `ui8_power_based_reference_voltage` | "volts", 24-54, div 0 | 36 |

#### Scenario: Riding-mode numbering
- **WHEN** riding modes are stored in `ui8_riding_mode`
- **THEN** 1 = power, 2 = torque, 3 = cadence, 4 = eMTB, 5 = hybrid; the assist-factor array indices are `POWER_MODE` 0, `TORQUE_MODE` 1, `CADENCE_MODE` 2, `eMTB_MODE` 3
- **AND** there is no hybrid assist-factor submenu
- **AND** the spelling "ridimg" is in the variable name only

_Source: `firmware/common/src/configscreen.c` `assistMenus` (~228); `firmware/common/include/eeprom.h:256-259`; `firmware/common/src/mainscreen.c` (~675-700)_

### Requirement: Assist factor submenus
The display SHALL provide four assist-factor submenus with nine "Level N" items each.

#### Scenario: Items
- **WHEN** "Power assist", "Torque assist", "Cadence assist" or "eMTB assist" is opened
- **THEN** items "Level 1".."Level 9" edit `ui8_assist_level_factor[mode][0..8]`, with these ranges and defaults:

| Submenu | Index | Range | Defaults L1..L9 |
|---|---|---|---|
| "Power assist" | `[POWER_MODE]` | 1-255, div 0 | 25, 50, 75, 100, 130, 160, 190, 220, 250 |
| "Torque assist" | `[TORQUE_MODE]` | 1-255 | 50, 70, 90, 120, 140, 160, 190, 220, 250 |
| "Cadence assist" | `[CADENCE_MODE]` | 1-255 | 25, 50, 75, 100, 130, 160, 190, 220, 250 |
| "eMTB assist" | `[eMTB_MODE]` | 21-255 | 40, 70, 100, 130, 160, 185, 210, 230, 250 |

- **AND** "eMTB assist" has a first item "Based on" (`ui8_eMTB_based_on_power`, enum "torque","power", default 1) before the nine levels
- **AND** the comment in `eeprom.h` says "MAX 254" while the menu range is up to 255 (discrepancy, motor-side effect **[UNVERIFIED]**)

_Source: `firmware/common/src/configscreen.c` `powerAssistMenus` (176), `torqueAssistMenus` (189), `cadenceAssistMenus` (202), `eMTBAssistMenus` (215); `firmware/common/include/eeprom.h:310-351`_

### Requirement: Walk assist menu
The display SHALL provide the "Walk assist" submenu with a feature switch and nine speed items.

#### Scenario: Items
- **WHEN** "Walk assist" is opened
- **THEN** item 1 is "Feature" (`ui8_walk_assist_feature_enabled`, enum "disable","enable", default 1) and items 2-10 are "Speed 1".."Speed 9" (`ui8_walk_assist_level_factor[0..8]`, "kph", 0-60, `div_digits` 1, step 1)
- **AND** stored defaults are 25, 25, 30, 30, 35, 35, 40, 45, 50, shown as 2.5, 2.5, 3.0, 3.0, 3.5, 3.5, 4.0, 4.5, 5.0 kph (converted to mph when imperial)
- **AND** walk assist is switched off when "Coast brake" is turned on (see "Coast-brake safety interlock")

_Source: `firmware/common/src/configscreen.c` `walkAssistMenus` (254); `firmware/common/include/eeprom.h` `DEFAULT_VALUE_WALK_ASSIST_*`_

### Requirement: Startup BOOST menu
The display SHALL provide the "Startup BOOST" submenu with 14 items for startup boost, startup assist and extended boost.

#### Scenario: Items
- **WHEN** "Startup BOOST" is opened
- **THEN** the items are:

| # | Title | Variable | Type / range | Default |
|---|---|---|---|---|
| 1 | "Feature" | `ui8_startup_motor_power_boost_feature_enabled` | enum "disable","enable" | 1 |
| 2 | "Boost torque factor" | `ui16_startup_boost_torque_factor` | "%", 1-500 | 300 |
| 3 | "Boost cadence step" | `ui8_startup_boost_cadence_step` | 10-50 | 20 |
| 4 | "Boost at zero" | `ui8_startup_boost_at_zero` | enum "cadence","speed","auto" | 2 |
| 5 | "Startup assist" | `ui8_startup_assist_feature_enabled` | enum "disable","manual","semi-aut","auto","extended" (0-4) | 0 |
| 6 | "Startup assist time" | `ui8_auto_startup_assist_time` | "sec", 1-50, div 1 | 10 (1.0 s) |
| 7 | "Auto start.timeout" | `ui8_auto_startup_assist_timeout` | "sec", 1-20, div 1 | 5 (0.5 s) |
| 8 | "Auto start.threshold" | `ui8_auto_startup_assist_threshold` | 8-20 | 10 |
| 9 | "Smooth start" | `ui8_smooth_start_enabled` | enum "disable","enable" | 1 |
| 10 | "Smooth start ramp" | `ui8_smooth_start_counter_set` | "%", 0-100 | 35 (comment "35% = 4.2 sec") |
| 11 | "Extended boost" | `ui8_extended_boost_enabled` | enum "disable","enable" | 0 |
| 12 | "Extended boost mul" | `ui8_extended_boost_multiplier` | 1-5 | 2 |
| 13 | "Ext.boost ramp down" | `ui8_extended_boost_ramp_down` | 1-5 | 3 |
| 14 | "Ext.boost threshold" | `ui8_extended_boost_threshold` | 1-20 | 3 |

- Startup-assist constants: MANUAL 1, SEMI 2, AUTO 3, extended 4; effect of "Assist with error" and "Coast brake" on these is described in their own requirements

_Source: `firmware/common/src/configscreen.c` `startupPowerMenus` (268); `firmware/common/include/eeprom.h` defaults_

### Requirement: Throttle/Temperature menu
The display SHALL provide the "Throttle/Temperature" submenu with 7 items for the optional ADC input, temperature display and brake input.

#### Scenario: Items
- **WHEN** "Throttle/Temperature" is opened
- **THEN** the items are:

| # | Title | Variable | Type / range | Default |
|---|---|---|---|---|
| 1 | "Feature" | `ui8_optional_ADC_function` | enum "disable","temperature","throttle" (0/1/2) | 0 |
| 2 | "Min limit" | `ui8_throttle_or_temperature_min_value_to_limit` | unit "C", 0-255 | alias (0 when feature disabled) |
| 3 | "Max limit" | `ui8_throttle_or_temperature_max_value_to_limit` | unit "C", 0-255 | alias |
| 4 | "Units" | `ui8_screen_temperature` | enum "auto","celsius","farenheit" (spelling as in code) | 0 |
| 5 | "Sensor type" | `ui8_temperature_sensor_type` | enum "LM35","TMP36" | 0 |
| 6 | "Brake" | `ui8_brake_input` | enum "brake","temperature" | 0 |
| 7 | "Virtual throttle step" | `ui8_throttle_virtual_step` | 1-100 | 5 |

- **AND** per-function defaults: temperature limits 65/85 °C, throttle ADC limits 47/176
- **AND** the aliasing behaviour is in "Throttle/Temperature limit aliasing"

_Source: `firmware/common/src/configscreen.c` `motorTempMenus` (302); `firmware/common/include/eeprom.h` `DEFAULT_VALUE_*TEMPERATURE*`, `DEFAULT_VALUE_ADC_THROTTLE_*`_

### Requirement: Variables menu
The display SHALL provide the "Variables" submenu with ten sub-submenus, each with six items for graph and threshold configuration of a main-screen variable.

#### Scenario: Submenus and items
- **WHEN** "Variables" is opened
- **THEN** the submenus are, in order: "Speed", "Efficiency", "Cadence", "human power", "motor power", "batt voltage", "batt current", "battery SOC", "motor temp", "motor speed"
- **AND** each contains "Graph auto max min", "Graph max", "Graph min", "Thresholds", "Max threshold" (edits `config_error_threshold`), "Min threshold" (edits `config_warn_threshold`)
- **AND** the graph items edit `g_graphVars[Var*]` (`.auto_max_min`, `.max`, `.min`) and the threshold items `g_vars[Var*]` (`.auto_thresholds`, `.config_error_threshold`, `.config_warn_threshold`); "Efficiency" thresholds edit `ui_vars.ui8_motor_efficiency_auto_thresholds/error_threshold/warn_threshold`
- **AND** the variable identifiers are `VarsWheelSpeed`, `VarsMotorEfficiency`, `VarsCadence`, `VarsHumanPower`, `VarsBatteryPower` ("motor power"), `VarsBatteryVoltage`, `VarsBatteryCurrent`, `VarsBatterySOC`, `VarsMotorTemp`, `VarsMotorERPS`

#### Scenario: Ranges per submenu
- **WHEN** the items are read
- **THEN** the option lists and ranges are:

| Submenu | Graph mode options | Graph max/min (div, step, unit) | Thresholds options | Max/Min threshold (div, step, unit) |
|---|---|---|---|---|
| "Speed" | "auto","man","semi" | 0-2000, div 1, step 10, "km" | "disabled","manual","auto" | 0-2000, div 1, step 10, "km" |
| "Efficiency" | "auto","man","semi" | 0-100, div 0, step 1, "" | "disabled","manual","auto" | 0-100, div 0, step 1, "" |
| "Cadence" | "auto","man" | 0-200, div 0, step 1, "" | "disabled","manual","auto" | 0-2000, div 1, step 10, "" |
| "human power" | "auto","man" | 0-5000, div 0, step 10, "" | "disabled","manual" | 0-2000, div 1, step 10, "" |
| "motor power" | "auto","man","semi" | 0-5000, div 0, step 10, "" | "disabled","manual","auto" | 0-2000, div 0, step 10, "" |
| "batt voltage" | "auto","man","semi" | 0-1000, div 1, step 1, "" | "disabled","manual","auto" | 0-2000, div 1, step 10, "" |
| "batt current" | "auto","man","semi" | 0-50, div 0, step 1, "" | "disabled","manual","auto" | 0-2000, div 1, step 10, "" |
| "battery SOC" | "auto","man" | 0-100, div 0, step 1, "" | "disabled","manual","auto" | 0-200, div 1, step 1, "" |
| "motor temp" | "auto","man","semi" | 0-200, div 0, step 1, "C" | "disabled","manual","auto" | 0-200, div 1, step 1, "C" |
| "motor speed" | "auto","man" | 0-2000, div 0, step 1, "" | "disabled","manual","auto" | 0-2000, div 1, step 1, "" |

#### Scenario: Enumeration values and defaults
- **WHEN** the options are stored
- **THEN** `GRAPH_AUTO_MAX_MIN_AUTO` 0, `_MANUAL` 1, `_SEMI_AUTO` 2; `FIELD_THRESHOLD_DISABLED` 0, `_MANUAL` 1, `_AUTO` 2
- **AND** EEPROM defaults: graph mode MANUAL (max 350, min 0) for `VarsWheelSpeed`, SEMI_AUTO for `VarsMotorEfficiency`, `VarsMotorTemp` (and `VarsMotorPWM`), AUTO for the rest; thresholds: wheel speed MANUAL (error 350, warn 300), efficiency AUTO (error 58, warn 68), other variables AUTO; "human power" thresholds are not set in the defaults (0 = disabled)
- **AND** **Quirk:** the threshold items use `div_digits` 1 with a large range (except "motor power", div 0), while the graph items of the same variable use different scaling; the semantics are owned by `configurable-fields`

#### Scenario: Not active submenus
- **WHEN** the menu arrays are compiled
- **THEN** **Not active:** the submenus "Watts/km" (`varBatteryPowerUsageMenus`, 461), "motor current" (`varMotorCurrentMenus`, 491), "motor pwm" (`varMotorPWMMenus`, 531) and "motor foc" (`varMotorFOCMenus`, 541) are commented out and not in `variablesMenus`

_Source: `firmware/common/src/configscreen.c` `varSpeedMenus` (411) … `varMotorERPSMenus` (521), `variablesMenus` (551); `firmware/common/include/screen.h:174-189`; `firmware/common/src/eeprom.c:253-299`_

### Requirement: Various menu
The display SHALL provide the "Various" submenu with a History errors submenu and items for lights, odometer and service reminders.

#### Scenario: Items
- **WHEN** "Various" is opened (860C variants)
- **THEN** the entries are:

| # | Title | Variable | Type / range | Default |
|---|---|---|---|---|
| 1 | "History errors" | submenu `errorsMenus` | see next requirement | — |
| 2 | "Lights" | `ui8_lights_enabled` | enum "disable","enable" | 1 |
| 3 | "Light sensor" | `ui8_light_sensor_enabled` | enum "disable","enable" | 0 |
| 4 | "Light sensitivity %" | `ui8_light_sensor_sensitivity` | 1-100 | 60 |
| 5 | "Light hysteresis %" | `ui8_light_sensor_hysteresis` | 1-20 | 10 |
| 6 | "Lights configuration" | `ui8_lights_configuration` | 0-8 | 0 |
| 7 | "Odometer" | `ui32_odometer_x10` | "km", 0-`UINT32_MAX`, div 1, step 10, hook `onSetConfigurationWheelOdometer` | 0 |
| 8 | "A service" | `ui8_service_a_distance_enable` | enum "disabled","chain","brakes","shocks","other" | 0 |
| 9 | "A service distance" | `ui16_service_a_distance` | "km", 0-10000, div 0, step 10, hook `onSetConfigurationServiceDistanceA` | 0 |
| 10 | "B service" | `ui8_service_b_distance_enable` | same options as "A service" | 0 |
| 11 | "B service distance" | `ui16_service_b_distance` | same as "A service distance", hook `onSetConfigurationServiceDistanceB` | 0 |

#### Scenario: Hooks
- **WHEN** "Odometer", "A service distance" or "B service distance" is committed while imperial is selected
- **THEN** the hook stores `(v*161)/100` in `rt_vars` (else `v`), because the value passed by the editor is the converted imperial value

#### Scenario: Automatic lights (860C variants)
- **WHEN** "Light sensor" is enabled
- **THEN** `auto_on_off_lights()` (every 100 ms) compares the light ADC with `threshold = sensitivity*30 + 1100` and `hysteresis << 5`: lights turn on if `threshold − hyst <= adc`; they turn off if `threshold + hyst >= adc` and a delay counter reached 100 ticks (10 s); it then calls `set_lcd_backlight()`
- **AND** the meaning of the "Lights configuration" values 0-8 is not decoded in display menus and is **[UNVERIFIED]**

_Source: `firmware/common/src/configscreen.c` `variousMenus` (387); `firmware/common/src/mainscreen.c` `auto_on_off_lights()` (2191), hooks (2033, 2050, 2057); `firmware/common/src/eeprom.c:899-902`_

### Requirement: History errors submenu
The display SHALL provide a "History errors" submenu listing the last four motor errors with the time elapsed since each, and a reset item.

#### Scenario: Items
- **WHEN** "Various" → "History errors" is opened
- **THEN** the items are: "Last error 1".."Last error 4" (`ui8_last_error[0..3]`, read-only); "Time since err 1".."Time since err 4" (`ui32_time_since_error[0..3]`, read-only, div 2); "Reset" (`ui8_history_errors_reset`, enum "no","yes")
- **AND** `update_last_errors()` refreshes the items at config entry; `last_error[i]` is byte i of `ui32_last_errors`
- **AND** "Time since err N" is days×100 + hours from `RTC_total_seconds − last_error_time` (shown as D.HH), and 0 when `last_error_time` is 0

#### Scenario: Reset
- **WHEN** "Reset" is "yes" and editing stops
- **THEN** `history_errors_reset()` (polled every 100 ms) clears the flag, `ui32_last_errors`, `last_error[]`, `time_since_error[]` and `last_error_time[]`
- **AND** the meaning of the error codes belongs to `screens-navigation`

_Source: `firmware/common/src/configscreen.c` `errorsMenus` (367); `firmware/common/src/mainscreen.c` `update_last_errors()` (2223), `history_errors_reset()` (2246)_

### Requirement: Display menu
The display SHALL provide the "Display" submenu with 12 items for clock, backlight, buttons, auto power off, units, reset and version.

#### Scenario: Items
- **WHEN** "Display" is opened
- **THEN** the items are:

| # | Title | Variable | Type / range | Default |
|---|---|---|---|---|
| 1 | "Clock field" | `ui8_time_field_enable` | enum "disable","clock","batt SOC %","batt volts" | 1 |
| 2 | "Clock hours" | `ui8_g_configuration_clock_hours` | "", 0-23, hook `onSetConfigurationClockHours` | RTC |
| 3 | "Clock minutes" | `ui8_g_configuration_clock_minutes` | "", 0-59, hook `onSetConfigurationClockMinutes` | RTC |
| 4 | "Brightness on" | `ui8_lcd_backlight_on_brightness` | "", 5-100, step 5, hook `onSetConfigurationDisplayLcdBacklightOnBrightness` | 20 |
| 5 | "Brightness off" | `ui8_lcd_backlight_off_brightness` | "", 5-100, step 5, hook `onSetConfigurationDisplayLcdBacklightOffBrightness` | 80 |
| 6 | "Buttons invert" | `ui8_buttons_up_down_invert` | enum "default","invert" | 0 |
| 7 | "Auto power off" | `ui8_lcd_power_off_time_minutes` | "mins", 0-255 | 30 (0 = disabled) |
| 8 | "Units" | `ui8_units_type` | enum "SI","Imperial" | 0 |
| 9 | "LCD type" | `g_lcd_ic_type` | read-only enum "ILI9481","ST7796","unknown" | — |
| 10 | "Reset to defaults" | `ui8_g_configuration_display_reset_to_defaults` | enum "no","yes" (action) | — |
| 11 | "Confirm reset" | `ui8_confirm_default_reset` | enum "no","yes" (action) | — |
| 12 | "OSF motor     v20.1C" | `g_tsdz2_firmware_version.patch` | read-only, "", div 1 | — |

#### Scenario: Clock items
- **WHEN** the clock items are shown
- **THEN** `clock_time()` copies the RTC hours/minutes into the flags on every pass, subtracting 12 from hours above 12 when Imperial is selected
- **AND** each hook calls `rtc_set_time()` with the new value plus the current other value
- **AND** the RTC is not part of the EEPROM struct; `ui32_seconds_at_shutdown` is saved and used to maintain the running total (see "Saved and not saved settings")
- **AND** the meaning of "Clock field" values in the main screen belongs to `configurable-fields`

#### Scenario: Backlight
- **WHEN** a brightness item is committed
- **THEN** the hook stores the value and calls `set_lcd_backlight()`, which uses "Brightness on" when `ui8_lights` is set and "Brightness off" otherwise
- **AND** `lcd_set_backlight_intensity()` divides by 5, clamps to 1..20 (5%..100%) and sets `TIM_SetCompare2(TIM3, v*2000)`

#### Scenario: LCD type label quirk
- **WHEN** the LCD IC is detected
- **THEN** **Quirk:** `lcd_IC_t` is `LCD_Unknown`=0, `LCD_ILI9481`=1, `LCD_ST7796`=2 but the labels are ordered "ILI9481"(0), "ST7796"(1), "unknown"(2), so unknown shows "ILI9481", ILI9481 shows "ST7796" and ST7796 shows "unknown"

#### Scenario: Firmware version label
- **WHEN** "OSF motor     v20.1C" is shown
- **THEN** its label text is hard-coded (five spaces) and the value is the motor firmware patch number (div 1) received from the motor
- **AND** the label's "v20.1C" may not match the running firmware **[UNVERIFIED]**

_Source: `firmware/common/src/configscreen.c` `displayMenus` (342); `firmware/860C_850C/src/mainscreen-850.c` `clock_time()` (~499), hooks (~509-542); `firmware/860C_850C/src/lcd.c` `lcd_set_backlight_intensity()` (72); `firmware/common/src/state.c` `set_lcd_backlight()` (~85)_

### Requirement: Technical menu
The display SHALL provide the "Technical" submenu with 11 read-only diagnostic items.

#### Scenario: Items
- **WHEN** "Technical" is opened
- **THEN** the read-only items are, in order: "ADC battery current" (`ui16_adc_battery_current`), "ADC throttle sensor" (`ui8_adc_throttle`), "Throttle sensor" (`ui8_throttle_adc_map`), "ADC torque sensor" (`ui16_adc_pedal_torque_sensor`), "ADC torque delta" (`ui16_adc_pedal_torque_delta`), "ADC torque boost" (`ui16_adc_pedal_torque_delta_boost`), "Pedal cadence" (`ui8_pedal_cadence`, "rpm"), "PWM duty-cycle" (`ui8_duty_cycle`), "Motor speed" (`ui16_motor_speed_erps`), "Motor FOC" (`ui8_foc_angle`), "Hall sensors" (`ui8_motor_hall_sensors`)
- **AND** all units are "" except "Pedal cadence" = "rpm"
- **AND** the values come from the motor status frame (see `display-motor-uart-protocol`)

_Source: `firmware/common/src/configscreen.c` `technicalMenus` (570)_

## Known gaps and uncertainties
- The Endless Sphere forum thread was not consulted; no code/forum discrepancies were checked and no `[FORUM-ONLY]` statements are made.
- Pixel layout, rows per page, paging/scroll-window behaviour and fonts of the configuration screen are not specified here and are **[UNVERIFIED]**; see `screens-navigation`.
- Button event values were only cited to show the 860C mapping; definitions and timings belong to `buttons-hotkeys`.
- Write-ID wraparound at 255 → 0 in `flash_write_words()`, flash page wear, and whether `sizeof(eeprom_data_t)` fits 1022 bytes could not be checked (no ARM toolchain headers available to compile a probe).
- The `assist_without_pedal` ordering in `copy_rt_to_ui_vars()` (extended boost versus offset check) is described from reading the code, not from a runtime test; whether the motor treats the flag differently during extended boost is not verified.
- The LCD type label order, the Fahrenheit reverse conversion, the "Kw/km" typo, the unsigned-compare at min = 0 and the int16 read of 16-bit values are code-level observations; their visible effect on real hardware was not verified.
- Motor-side use of the configuration values (including "Overcurrent delay", "Motor deceleration" = 100, "Lights configuration" values 0-8 and assist factors above 254) cannot be verified from display code.
- Possible copy-paste bug in `eeprom.c` (~940) where `batteryPowerGraph` x-axis configuration reads `batteryPowerUsageField` data; out of scope here (see `configurable-fields`).
- The graph and threshold EEPROM defaults listed for "Variables" were taken from `eeprom.c:253-299` (non-SW102 block of `m_eeprom_data_defaults`); the semantics of graph modes and thresholds belong to `configurable-fields`.
