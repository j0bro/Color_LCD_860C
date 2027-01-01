# Configurable Numeric and Graphic Fields Specification

## Purpose
Baseline of the as-built behavior of the configurable data fields and graphs on the 860C main screens (firmware/common and firmware/860C_850C, TSDZ2 OSF color display): field data model, selectable field catalogue, slot layout, storage and defaults, graphs, unit conversion, threshold colors. SW102 and the 850C are mentioned only where they differ. Other capabilities own the neighbouring topics: `screens-navigation` (fixed elements, boot, errors), `config-menus` (menu catalogue, ranges), `buttons-hotkeys` (button events), `display-motor-uart-protocol` (UART frames).

## Requirements

### Requirement: Field variant model
The display SHALL describe every on-screen element as a `Field` with one of 10 variants (`FieldVariant`), and SHALL render a field through the renderer that matches its variant.

#### Scenario: Variant enumeration
- **WHEN** the firmware renders a `FieldLayout` entry
- **THEN** it calls `renderers[field->variant]`, using the numeric values below

| Value | Variant | Use |
|---|---|---|
| 0 | `FieldDrawTextRW` | text in RAM (`socField`, `timeField`) |
| 1 | `FieldDrawTextRO` | constant text |
| 2 | `FieldFill` | filled box |
| 3 | `FieldMesh` | mesh fill |
| 4 | `FieldScrollable` | menu list (see `config-menus`) |
| 5 | `FieldEditable` | numeric, enum or read-only string value (all catalogue fields and graph sources) |
| 6 | `FieldCustom` | custom render callback (`warnField`) |
| 7 | `FieldGraph` | history graph |
| 8 | `FieldCustomizable` | user-selectable indirection to another field (slots and graph selectors) |
| 9 | `FieldEnd` | terminator; `renderEnd` asserts if ever rendered |

_Source: `firmware/common/include/screen.h` `FieldVariant`; `firmware/common/src/screen.c` `renderers[]`, `renderEnd`_

### Requirement: Field state split and layout record
The display SHALL keep the mutable state of a field in a RAM `FieldRW` record and the constant definition in a `Field` record, and SHALL place each field on screen with a `FieldLayout` record.

#### Scenario: Record members
- **WHEN** a field is defined in firmware/common/src/mainscreen.c
- **THEN** its `Field` holds `variant`, a `rw` pointer and a variant union (`editable`, `graph`, `customizable`)
- **AND** its `FieldRW` holds `dirty`, `blink`, `is_selected`, a 2-bit `visibility`, threshold data (`auto_thresholds` pointer, `previous_color`, `warn_threshold`, `error_threshold`, `config_warn_threshold*`, `config_error_threshold*`) and graph data (`x_axis_scale`, `x_axis_scale_config`, `GraphData *data[3]`)

#### Scenario: Layout and alignment members
- **WHEN** a screen lists a field
- **THEN** the `FieldLayout` supplies `x`, `y`, `width`, `height`, `border`, `color`, `align_x/y`, `label_align_x/y`, `unit_align`, `show_units`, `inset_x/y`, `field`, `font` and `old_editable`
- **AND** `AlignmentX` values are AlignDefault = 0, AlignCenter = 0, AlignLeft = 1, AlignRight = 2, AlignHidden = 3
- **AND** `AlignmentY` values are AlignCenterY = 0, AlignTop = 1, AlignBottom = 2, and `ShowUnits` values are Show = 0, Hide = 1
- **AND** `FielVisibility` values are FieldVisible = 0, FieldTransitionNotVisible = 1, FieldNotVisible = 2, FieldTransitionVisible = 3

_Source: `firmware/common/include/screen.h` `Field`, `FieldRW`, `FieldLayout`, `AlignmentX`, `AlignmentY`, `FielVisibility`; `XbyEighths()` at screen.h:575_

### Requirement: Read-only numeric field definition
The display SHALL define each read-only numeric field with the macro `FIELD_READONLY_UINT(label, target, units, ...)`, which derives the value size (1, 2 or 4 bytes) from the target type and sets both thresholds to -1 (no color).

#### Scenario: Macro defaults
- **WHEN** a field is created with `FIELD_READONLY_UINT`
- **THEN** its `typ` is `EditUInt` (0), `read_only` is true, and `warn_threshold` and `error_threshold` start at -1
- **AND** `FIELD_READONLY_STRING` creates an `ReadOnlyStr` (2) field whose `target` is a RAM char array, and `FIELD_GRAPH` creates a `FieldGraph` with `.blink = true`
- **AND** `EditableType` values are EditUInt = 0, EditEnum = 1, ReadOnlyStr = 2

#### Scenario: Fourth macro argument lands in div_digits
- **WHEN** a field passes `true` or `false` as the fourth macro argument, for example `FIELD_READONLY_UINT("speed", &x, "kph", true, .div_digits = 1)`
- **THEN** C99 positional initialization stores that value in the member that follows `units`, which is `div_digits` (not `hide_fraction`)
- **AND** a later `.div_digits = N` in the same call overrides it, so the result is N
- **AND** fields with no `.div_digits` get `div_digits` 0 (`false` = 0), so `hide_fraction` is never true for any catalogued field or graph source

**Quirk:** `fieldAlternate` is defined as `FIELD_READONLY_UINT(buf, &ui16_m_alternate_field_value, "", 0, 2500, .div_digits = 0,)`. The values 0 and 2500 are stored in `div_digits` and `hide_fraction`, so `min_value` and `max_value` stay 0. **[UNVERIFIED]** The initializer result was confirmed with a host compiler on a reduced struct, not with the arm-none-eabi toolchain.

_Source: `firmware/common/include/screen.h` `FIELD_READONLY_UINT` (line 379), `FIELD_READONLY_STRING` (383), `FIELD_GRAPH` (399); `firmware/common/src/mainscreen.c:142-184`_

### Requirement: Numeric value formatting
The display SHALL format a numeric field value as an integer when `div_digits` is 0 and as a fixed-point decimal with `div_digits` fractional digits otherwise.

#### Scenario: Integer field
- **WHEN** `div_digits` is 0 and the value is 85
- **THEN** the field text is "85" (`"%lu"`)

#### Scenario: Fixed-point field
- **WHEN** `div_digits` is 1 and the value is 253, or `div_digits` is 2 and the value is 1234
- **THEN** the field text is "25.3" or "12.34" (`"%ld.%0*lu"` with quotient, zero-padded remainder)

#### Scenario: Value size and sign
- **WHEN** the value is read from `editable.target`
- **THEN** size 1 is read as uint8, size 2 as **signed** int16, and size 4 as int32 (`getEditableNumber`)
- **AND** `hide_fraction` (integer part only) exists in the code but is never true (see "Fourth macro argument lands in div_digits")

_Source: `firmware/common/src/screen.c` `getEditableString()` (line 843), `getEditableNumber()` (601)_

### Requirement: Read-only string fields
The display SHALL show string-valued catalogue fields (up time, trip A time, trip B time) from a RAM char array of `MAX_TIMESTR_LEN` (8) bytes that is rewritten only when the text changes.

#### Scenario: Up time text
- **WHEN** `up_time()` runs and the minute count of `rtc_get_time_since_startup()` differs from the last one
- **THEN** the text becomes `"%d:%02d"` with hours and minutes since power-on (for example "0:07", "12:30")

#### Scenario: Trip time text
- **WHEN** `updateTripTime()` converts a trip time in seconds
- **THEN** it uses `t = seconds % 86400`
- **AND** the text is `"%d:%02d"` as hours:minutes when hours > 0, otherwise `"%d:%02d"` as minutes:seconds
- **AND** the string is rewritten only if it differs from the current text

_Source: `firmware/common/src/mainscreen.c` `up_time()` (1155), `trip_time()` (1167), `updateTripTime()` (1172); `MAX_TIMESTR_LEN`_

### Requirement: Customizable field indirection
The display SHALL resolve a `FieldCustomizable` entry at render time as `choices[*selector]`, where `choices` is a NULL-terminated array of fields and `selector` is a `uint8_t` in `ui_vars`.

#### Scenario: Selector maps to a field
- **WHEN** a slot has selector value 13 and `choices` is `customizables[]`
- **THEN** the slot renders `batteryPowerField` ("motor power")

#### Scenario: No range check
- **WHEN** a stored selector is greater than or equal to the number of choices
- **THEN** `getField()` still computes `choices[*selector]` with no bounds check and no fallback
- **AND** the result is undefined behavior **[UNVERIFIED]** (no code path clamps it)

_Source: `firmware/common/src/screen.c` `getField()` (278), `renderCustomizable()`; `FIELD_CUSTOMIZABLE` (screen.h:401)_

### Requirement: Render refresh rules
The display SHALL refresh the screen every `UPDATE_INTERVAL_MS` (100 ms) and SHALL redraw a field only when it is dirty, its value or color changed, or a blink phase changed for a blinking or selected field.

#### Scenario: Timing constants
- **WHEN** `screenUpdate()` runs
- **THEN** `screenUpdateCounter` increments each call and `blinkOn` toggles every `BLINK_INTERVAL_MS` / `UPDATE_INTERVAL_MS` = 300 / 100 = 3 calls
- **AND** `REALTIME_INTERVAL_MS` is 100

#### Scenario: Redraw decision
- **WHEN** `needsRender()` evaluates a field
- **THEN** it skips `FieldNotVisible`, always renders the two transition visibilities, renders when `dirty`, renders on a blink change if `rw->blink` or `is_selected`, and always calls editables (they decide for themselves)
- **AND** `renderEditable()` redraws when the value text changed, the color changed, the text length changed (full clear) or a customizing blink happened

_Source: `firmware/common/src/screen.c` `screenUpdate()` (2200), `needsRender()` (296), `renderEditable()` (1098); `firmware/common/include/screen.h` `BLINK_INTERVAL_MS`, `UPDATE_INTERVAL_MS`_

### Requirement: Selectable field catalogue order
The display SHALL offer the customizable slot values from the NULL-terminated array `customizables[]` and SHALL store the position in that array (not a name) in EEPROM.

#### Scenario: Catalogue size and stability
- **WHEN** the 860C build is compiled
- **THEN** `customizables[]` has 29 entries (index 0 to 28)
- **AND** the source comment requires new entries only at the end, because indexes are stored in EEPROM

#### Scenario: SW102 difference
- **WHEN** the SW102 build is compiled
- **THEN** entries 23 to 26 (trip used Wh and trip Wh/km) are removed, efficiency becomes 23 and threshold becomes 24, and labels use the shorter `_S(long, short)` strings; the 860C always uses the long string

_Source: `firmware/common/src/mainscreen.c` `customizables[]` (192-225)_

### Requirement: Selectable field table
The display SHALL offer the following 29 values for every customizable slot, each with the source, unit string and `div_digits` shown.

#### Scenario: Catalogue entries
- **WHEN** the user cycles the choices of a slot
- **THEN** the entries appear in this order

| Idx | Label (860C) | Source variable | Unit string | div_digits | Imperial conversion |
|---|---|---|---|---|---|
| 0 | up time | RAM string from `up_time()` | none | string | none |
| 1 | odometer | `ui_vars.ui32_odometer_x10` | km | 1 | km to mi |
| 2 | A trip dist | `ui32_trip_a_distance_x10` | km | 1 | km to mi |
| 3 | A trip time | RAM string from `updateTripTime` | none | string | none |
| 4 | A avg speed | `ui16_trip_a_avg_speed_x10` | kph | 1 | kph to mph |
| 5 | A max speed | `ui16_trip_a_max_speed_x10` | kph | 1 | kph to mph |
| 6 | B trip dist | `ui32_trip_b_distance_x10` | km | 1 | km to mi |
| 7 | B trip time | RAM string | none | string | none |
| 8 | B max speed | `ui16_trip_b_max_speed_x10` | kph | 1 | kph to mph |
| 9 | B avg speed | `ui16_trip_b_avg_speed_x10` | kph | 1 | kph to mph |
| 10 | speed | `ui_vars.ui16_wheel_speed_x10` | kph | 1 | kph to mph |
| 11 | cadence | `ui_vars.ui8_pedal_cadence_filtered` | rpm | 0 | none |
| 12 | human power | `ui16_m_pedal_power_filtered` | W | 0 | none |
| 13 | motor power | `ui16_m_battery_power_filtered` | W | 0 | none |
| 14 | batt voltage | `ui_vars.ui16_battery_voltage_filtered_x10` | empty | 1 | none |
| 15 | batt current | `ui16_m_battery_current_filtered_x10` | empty | 1 | none |
| 16 | motor current | `ui16_m_motor_current_filtered_x10` | empty | 1 | none |
| 17 | battery SOC | `ui8_g_battery_soc` | % | 0 | none |
| 18 | motor temp | `ui_vars.ui8_motor_temperature` | C | 0 | C to F (per Fahrenheit flag) |
| 19 | motor speed | `ui_vars.ui16_motor_speed_erps` | empty | 0 | none |
| 20 | motor pwm | `ui_vars.ui8_duty_cycle` | empty | 0 | none |
| 21 | motor foc | `ui_vars.ui8_foc_angle` | empty | 0 | none |
| 22 | "Wh/km" or "Wh/mi" (RAM label, 6 bytes) | `ui_vars.battery_energy_km_value_x100` | Wh/km | 2 | Wh/km to Wh/mi |
| 23 | A used Wh | `ui_vars.ui32_wh_x10_trip_a` | empty | 1 | none |
| 24 | B used Wh | `ui_vars.ui32_wh_x10_trip_b` | empty | 1 | none |
| 25 | "A Wh/km" or "A Wh/mi" (RAM label, 8 bytes) | `ui32_trip_a_wh_km_value_x100` | Wh/km | 2 | Wh/km to Wh/mi |
| 26 | "B Wh/km" or "B Wh/mi" (RAM label, 8 bytes) | `ui32_trip_b_wh_km_value_x100` | Wh/km | 2 | Wh/km to Wh/mi |
| 27 | efficiency | `ui_vars.ui8_motor_efficiency` | empty | 0 | none |
| 28 | threshold | `ui_vars.ui8_adc_pedal_torque_increment` | empty | 0 | none |

- Label text is exactly as in the code (lower case, "batt voltage", "A avg speed", and so on).
- Entry 28 is defined as `motorFieldWeakeningField` but its label and source show the pedal-torque ADC increment, not field weakening.
- The battery and motor current values are `ui16_battery_current_filtered_x5 * 2` and `ui16_motor_current_filtered_x5 * 2` (`batteryCurrent()` at mainscreen.c:1950, `motorCurrent()` at 2028).

_Source: `firmware/common/src/mainscreen.c:142-225`_

### Requirement: Power value rounding
The display SHALL round the motor power and human power values before it shows them, with a step that grows with the value.

#### Scenario: Motor power (`batteryPower()`)
- **WHEN** the filtered battery power is below 250 W
- **THEN** the shown value is rounded to the nearest 10 W
- **AND** from 250 W to below 500 W it is rounded to the nearest 20 W
- **AND** at 500 W or more it is shown unchanged

#### Scenario: Human power (`pedalPower()`)
- **WHEN** the filtered pedal power is above 500 W
- **THEN** it is rounded to the nearest 20 W
- **AND** above 200 W up to 500 W it is rounded to the nearest 10 W, above 10 W up to 200 W to the nearest 5 W, and at 10 W or less it is shown unchanged

**Quirk:** The source comments ("loose resolution under 200W/400W", "500 ???") do not match these thresholds. The code is the reference.

_Source: `firmware/common/src/mainscreen.c` `batteryPower()` (2064), `pedalPower()` (2082)_

### Requirement: Motor temperature source
The display SHALL show a motor temperature of 0 unless the optional ADC input is configured as a temperature sensor.

#### Scenario: Sensor mode
- **WHEN** `ui8_optional_ADC_function` is NOT_IN_USE or THROTTLE_CONTROL
- **THEN** `ui_vars.ui8_motor_temperature` is 0
- **AND** when it is TEMPERATURE_CONTROL the value comes from byte 10 of the motor status frame; with the TMP36 sensor selected, 50 is subtracted and the result has a floor of 0

_Source: `firmware/common/src/state.c` (lines 1447-1467)_

### Requirement: Battery energy per distance value
The display SHALL calculate the Wh/km value per 0.1 km step and SHALL reset it to 0 after a fixed time without a 0.1 km step.

#### Scenario: Wh/km update
- **WHEN** the 0.1 km flag (`ui8_01km_flag`) is set
- **THEN** `battery_energy_h_km.ui32_value_x100` becomes `sum_x50 / 1800`
- **AND** the graph source `ui32_value_x10` is `x100 / 10`

#### Scenario: Timeout reset
- **WHEN** 600 cycles of 100 ms (60 s) pass with no 0.1 km step
- **THEN** the value is set to 0
- **AND** the source comment says "2 minutes" (discrepancy: 600 × 100 ms = 60 s)

_Source: `firmware/common/src/state.c` (lines 739-760)_

### Requirement: Trip energy fields
The display SHALL calculate trip A and trip B used Wh and Wh per distance once per second, and SHALL NOT guard the Wh per distance division against zero distance.

#### Scenario: Trip Wh per distance
- **WHEN** `rt_calc_wh` runs (build without SW102)
- **THEN** `ui32_trip_a_wh_km_value_x100 = wh_x10_trip_a * 100 / ui32_trip_a_distance_x10`, and the same for trip B

**Quirk:** There is no zero-distance check. **[UNVERIFIED]** Cortex-M3 integer divide by zero returns 0 by default, so the field probably shows 0.00; the trap setting was not checked.

_Source: `firmware/common/src/state.c` `rt_calc_wh` (lines 642-680, division at 677-678)_

### Requirement: Motor efficiency calculation
The display SHALL calculate the motor efficiency value every 100 ms from battery power, pedal power, currents, ERPS, FOC angle and a winding factor, and SHALL limit it to 80.

#### Scenario: Loss model
- **WHEN** `motor_efficiency()` runs and `rt_vars.ui16_battery_power_filtered` > 0 and ERPS > 0
- **THEN** efficiency = (battery power × 100 − total losses) / battery power, clamped to `MAX_MOTOR_EFFICIENCY` (80), then smoothed with `filter(temp, eff, 6)`
- **AND** the losses (W × 100) are: battery-current² and motor-current² terms = `current_x5² × winding / 148` each; speed term = `erps × 100 / 24`; load term = `(foc_angle + field_weakening_angle) × 410`; a constant 220 (plus 120 when `ui8_pwm_frequency_flag` is 1); minus a human-power term `((speed + load) × 20 / 100) / (battery_power + pedal_power) × pedal_power`
- **AND** the winding factors are 134 (48 V, index 0) and 100 (36 V, index 1)

#### Scenario: Idle or no data
- **WHEN** battery power is 0 or ERPS is 0
- **THEN** the efficiency is 0

**Quirk:** The human-power term divides by (battery power + pedal power) with no zero guard. **[UNVERIFIED]** Whether this divide can run with both values 0 on the target was not checked.

_Source: `firmware/common/src/mainscreen.c` `motor_efficiency()` (2260-2320), constants at 2261-2272; `filter()`, `map()` in `firmware/common/src/utils.c`_

### Requirement: Slot count and screen mapping
The display SHALL provide 12 customizable numeric slots on the 860C, four on each of the three main screens, and one customizable graph per main screen.

#### Scenario: Slot to screen map
- **WHEN** the 860C main screens are built (`firmware/860C_850C/src/mainscreen-850.c`)
- **THEN** `mainScreen1` holds `custom1` to `custom4` and `graph1`, `mainScreen2` holds `custom5` to `custom8` and `graph2`, `mainScreen3` holds `custom9` to `custom12` and `graph3`
- **AND** `custom1` to `custom12` use `ui_vars.field_selectors[0..11]` and all use `customizables[]` as choices
- **AND** `screens[] = { &mainScreen1, &mainScreen2, &mainScreen3, NULL }`
- **AND** `NUM_CUSTOMIZABLE_FIELDS` is 12 (860C) and 6 (SW102)

**Quirk:** The comment at `state.h` ("0 is the graph, 1-4 ...") and the note at `mainscreen.c:327` (field_selectors[0] used for the graph selector on the 850C) are stale. The graph selectors are in `graphs_field_selectors[3]`.

_Source: `firmware/860C_850C/src/mainscreen-850.c:134-487`; `firmware/common/src/mainscreen.c:328-342`; `firmware/common/include/state.h:430-431`_

### Requirement: Slot geometry
The display SHALL draw each numeric slot as a 156 × 72 pixel cell in a two-column, two-row grid below the top bar.

#### Scenario: Cell positions
- **WHEN** a main screen is shown
- **THEN** the four slots of the screen are placed as in the table (the screen is 320 × 480)

| Order on screen | x | y | width | height |
|---|---|---|---|---|
| 1st (custom1, 5, 9) | 1 | 161 | 156 | 72 |
| 2nd (custom2, 6, 10) | 161 | 161 | 156 | 72 |
| 3rd (custom3, 7, 11) | 1 | 240 | 156 | 72 |
| 4th (custom4, 8, 12) | 161 | 240 | 156 | 72 |

- Width is `XbyEighths(4) - 4` (= 156); right column x is `XbyEighths(4) + 1` (= 161).
- Each slot uses `MEDIUM_NUMBERS_TEXT_FONT` (FONT_24X40), `align_x` AlignCenter, `inset_y` 12, `inset_x` 0, `label_align_y` AlignTop and no border.
- The graph area is x = 0, y = 322, width 320 (`SCREEN_WIDTH`), height 136.
- **[UNVERIFIED]** Pixel positions are read from the layout tables only; no on-device check was done.

_Source: `firmware/860C_850C/src/mainscreen-850.c` (layout tables); `firmware/common/include/ugui_config.h:61-62`_

### Requirement: Slot label and value rendering
The display SHALL draw each slot as a small label at the top and the value beneath it, and SHALL NOT draw the unit string in a slot.

#### Scenario: Label above value
- **WHEN** a numeric slot is rendered
- **THEN** the label is centered at the top in `SMALL_TEXT_FONT` (FONT_10X16) in `LABEL_COLOR` (C_WHITE_SMOKE)
- **AND** the value is drawn in FONT_24X40 at a vertical offset of the label height (16) plus `inset_y` (12)

#### Scenario: Units never drawn
- **WHEN** a slot shows a field such as "speed" or "motor temp"
- **THEN** no unit text ("kph", "mph", "C", "F", "W") appears, because `renderEditable()` draws units only when `show_units == Show`, the type is `EditUInt` and the label is hidden, and slots always show the label
- **AND** the unit string still controls the imperial conversion of the value (see "Unit conversion rules")

_Source: `firmware/common/src/screen.c` `renderEditable()` (1098-1320, units at 1310); `firmware/860C_850C/src/mainscreen-850.c`_

### Requirement: Slot default assignment
The display SHALL start with the default field in each slot when the EEPROM is blank or its version is not accepted.

#### Scenario: Default slot table
- **WHEN** EEPROM defaults are used (`eeprom.c` `m_eeprom_data` initializer, 860C branch)
- **THEN** `field_selectors[0..11]` are as in the table

| Screen | Slot | Index | Field |
|---|---|---|---|
| 1 | custom1 | 1 | odometer |
| 1 | custom2 | 12 | human power |
| 1 | custom3 | 0 | up time |
| 1 | custom4 | 13 | motor power |
| 2 | custom5 | 2 | A trip dist |
| 2 | custom6 | 4 | A avg speed |
| 2 | custom7 | 23 | A used Wh |
| 2 | custom8 | 25 | A Wh/km |
| 3 | custom9 | 20 | motor pwm |
| 3 | custom10 | 14 | batt voltage |
| 3 | custom11 | 11 | cadence |
| 3 | custom12 | 15 | batt current |

- `graphs_field_selectors` default is {0 speed, 5 Wh/km, 4 motor power} for screens 1, 2, 3.
- The SW102 defaults are 12, 13, 0, 2, 13, 20 (six slots).

_Source: `firmware/common/src/eeprom.c:214-247`_

### Requirement: Slot storage and persistence
The display SHALL keep the slot and graph selectors in `ui_vars.field_selectors[NUM_CUSTOMIZABLE_FIELDS]` and `ui_vars.graphs_field_selectors[3]`, and SHALL write them to EEPROM only when the EEPROM variables are saved.

#### Scenario: Load and save
- **WHEN** the EEPROM is read at boot
- **THEN** `COPY_ARRAY` copies both arrays into `ui_vars` and no value is validated or clamped
- **AND** `eeprom_write_variables()` copies them back and writes them

#### Scenario: When a save happens
- **WHEN** the user stops customizing
- **THEN** `screenOnPress` calls `curScreen->onCustomized` only if it is not NULL, and no screen in this repository sets `onCustomized`, so nothing is saved at that moment
- **AND** the selections are saved by `lcd_power_off()` (power off) and by `configExit()` (leaving the configuration menu)

**[UNVERIFIED]** If the display loses power without calling `lcd_power_off()`, the new selection is lost; this path was not traced.

_Source: `firmware/common/src/eeprom.c:726-727, 1120-1121`; `firmware/common/include/eeprom.h:67-68`; `firmware/common/src/screen.c:2144`; `firmware/860C_850C/src/lcd.c` `lcd_power_off()`; `firmware/common/src/configscreen.c` `configExit()` (653)_

### Requirement: EEPROM version handling for selectors
The display SHALL accept stored data for EEPROM versions 0x40 to 0x52 (`EEPROM_MIN_COMPAT_VERSION` to `EEPROM_VERSION`) and SHALL use the defaults for any other version.

#### Scenario: Version outside the range
- **WHEN** the stored version is below 0x40 or above 0x52
- **THEN** all defaults (including selectors and graph settings) are used

#### Scenario: Older supported version
- **WHEN** the stored version is from 0x40 to 0x51
- **THEN** a fall-through migration switch applies new defaults (0x50 sets the battery power usage x-axis to AUTO and the efficiency defaults, 0x51 sets the SOC enable array) and the stored selectors are kept

_Source: `firmware/common/include/eeprom.h:19, 26`; `firmware/common/src/eeprom.c` (lines 371, 400-520)_

### Requirement: Customizing mode entry
The display SHALL allow the user to change slot fields only while the assist level is 0, and SHALL start customizing with the `SCREENCLICK_START_CUSTOMIZING` button event.

#### Scenario: Assist gate
- **WHEN** `ui8_assist_level` is not 0
- **THEN** `screenOnPress` does not call `onPressCustomizing`, so customizing cannot start or continue

#### Scenario: Start and stop events on the 860C
- **WHEN** the build is 860C, 860C V12 or V13
- **THEN** `SCREENCLICK_START_CUSTOMIZING` and `SCREENCLICK_STOP_CUSTOMIZING` are both `M_LONG_CLICK` (value 2048)
- **AND** on the 850C and 850C 2021 start is `UPDOWN_LONG_CLICK` and stop is `ONOFF_LONG_CLICK`
- **AND** the button timing and key mapping belong to `buttons-hotkeys`

_Source: `firmware/common/src/screen.c` `screenOnPress()` (2153-2170), `onPressCustomizing()` (2079); `firmware/common/include/screen.h:589-617`_

### Requirement: Customizing mode field selection
The display SHALL let the user step through the customizable fields of the current screen and change the field choice of the selected one.

#### Scenario: Select and change
- **WHEN** customizing is active
- **THEN** `selectNextCustomizableField()` collects at most 5 `FieldCustomizable` layout entries (4 slots and 1 graph) and ONOFF_CLICK moves to the next one with wrap
- **AND** UP_CLICK selects the next choice, and wraps to index 0 at the NULL terminator
- **AND** DOWN_CLICK selects the previous choice, and wraps to the last choice from index 0
- **AND** the selected slot blinks every 300 ms between its value and black

_Source: `firmware/common/src/screen.c` `selectNextCustomizableField()` (2003-2040), `changeCurrentCustomizableField()` (2045), `renderEditable()` blink logic_

### Requirement: Graph x-axis customizing mode
The display SHALL let the user change the graph x-axis scale configuration in a sub-mode that is toggled with UPDOWN_LONG_CLICK.

#### Scenario: Toggle and change
- **WHEN** the user gives UPDOWN_LONG_CLICK while customizing
- **THEN** the selected graph becomes `g_CustomizingGraphXAxis` and the slot selection is put aside
- **AND** UP_CLICK and DOWN_CLICK step `x_axis_scale_config` through 0 (15M), 1 (1H), 2 (4H), 3 (AUTO) with wrap
- **AND** a second UPDOWN_LONG_CLICK restores the slot selection

#### Scenario: Stop event dereferences
- **WHEN** the stop event arrives
- **THEN** the code writes through `g_curCustomizingField` and `g_CustomizingGraphXAxis` with no NULL check (in normal customizing the x-axis pointer is NULL, in x-axis mode the field pointer is NULL)
- **AND** the runtime result is **[UNVERIFIED]** (not run on target; the flow is the as-built code path)

_Source: `firmware/common/src/screen.c` `changeXAxis()` (2063), `onPressCustomizing()` (2079-2150); `graph_x_axis_scale_config_t` in screen.h_

### Requirement: Graph slot definition
The display SHALL show one graph per main screen, chosen from 14 graph sources through `graph1`, `graph2` and `graph3`.

#### Scenario: Graph choices
- **WHEN** the user cycles the graph of a screen
- **THEN** the choices are, in this order: 0 wheelSpeed, 1 motorEfficiency, 2 cadence, 3 humanPower, 4 batteryPower, 5 batteryPowerUsage, 6 batteryVoltage, 7 batteryCurrent, 8 motorCurrent, 9 batterySOC, 10 motorTemp, 11 motorErps, 12 pwmDuty, 13 motorFOC
- **AND** `graph1`, `graph2`, `graph3` use selectors `ui_vars.graphs_field_selectors[0..2]` and share the same choice list, so a variable has one data history and one x-axis setting for all three screens
- **AND** the trip distance graph is commented out

_Source: `firmware/common/src/mainscreen.c` `graph1` (271), `graph2` (288), `graph3` (305), `graphs[3]` (322)_

### Requirement: Graph source table
The display SHALL feed each graph from a dedicated `rt_vars` based source field.

#### Scenario: Graph sources
- **WHEN** a graph is drawn
- **THEN** its label (above the graph) and axis value format come from the source field in the table

| Graph | Source variable | Label | Unit string | div_digits |
|---|---|---|---|---|
| wheelSpeed | `rt_vars.ui16_wheel_speed_x10` | speed | km | 1 |
| motorEfficiency | `rt_vars.ui8_motor_efficiency` | efficiency | empty | 0 |
| cadence | `rt_vars.ui8_pedal_cadence_filtered` | cadence | empty | 0 |
| humanPower | `rt_vars.ui16_pedal_power_filtered` | human power | empty | 0 |
| batteryPower | `rt_vars.ui16_battery_power_filtered` | motor power | empty | 0 |
| batteryPowerUsage | `rt_vars.battery_energy_h_km.ui32_value_x10` | "Wh/km" or "Wh/mi" (RAM) | Wh/km | 1 |
| batteryVoltage | `rt_vars.ui16_battery_voltage_filtered_x10` | battery voltage | empty | 1 |
| batteryCurrent | `ui16_m_battery_current_filtered_x10` | battery current | empty | 1 |
| motorCurrent | `ui16_m_motor_current_filtered_x10` | motor current | empty | 1 |
| batterySOC | `ui8_g_battery_soc` | battery SOC | empty | 0 |
| motorTemp | `rt_vars.ui8_motor_temperature` | motor temperature | C | 0 |
| motorErps | `rt_vars.ui16_motor_speed_erps` | motor speed | empty | 0 |
| pwmDuty | `rt_vars.ui8_duty_cycle` | pwm duty-cycle | empty | 0 |
| motorFOC | `rt_vars.ui8_foc_angle` | motor foc | empty | 0 |

- Graph sources apply no power rounding, so they differ from the slot values for motor power and human power.
- Each graph is `FIELD_GRAPH(&source, .min_threshold = -1, .graph_vars = &g_graphVars[Vars*])`; `min_threshold` is declared but no code reads it. **[UNVERIFIED]** Purpose unknown.

_Source: `firmware/common/src/mainscreen.c:232-266`_

### Requirement: Graph data start
The display SHALL start graph sampling only after the motor variables are stable, and SHALL bind a data pool to each graph the first time it is sampled.

#### Scenario: Startup delay
- **WHEN** the display boots
- **THEN** `activeGraphs` is NULL and `rt_graph_process()` does nothing
- **AND** `rt_first_time_management()` sets `activeGraphs = graphs[g_showNextScreenIndex]` once `ui8_g_motorVariablesStabilized` is set (about 5 s, counter > 50 ticks, motor state READY or SIMULATING)

#### Scenario: Pool binding
- **WHEN** a graph in the choice list has no data yet
- **THEN** it takes 3 `GraphData` entries from `g_graphData[numGraphs][0..2]`, with `assert(numGraphs < VARS_SIZE)` (VARS_SIZE is 15, 14 graphs exist)
- **AND** all 14 graphs collect data at the same time, not only the shown one

_Source: `firmware/common/src/state.c` `rt_first_time_management()` (861-876), call of `rt_graph_process()` (1584); `firmware/common/src/screen.c` `rt_graph_process()` (2375), `graph_init()` (2449)_

### Requirement: Graph sampling intervals
The display SHALL keep three time scales per graph, each as a ring buffer of 247 points, fed from a 100 ms accumulation.

#### Scenario: Interval table
- **WHEN** `rt_graph_process()` counts 100 ms cycles
- **THEN** a point is added at the integer-divided intervals below, and each point is the average of the accumulated samples

| Scale index | Label | Constant (ms) | Real interval | Span of 247 points |
|---|---|---|---|---|
| 0 | "15" | `GRAPH_DATA_0_INTERVAL_MS` 3644 | 36 cycles = 3.6 s | about 14.8 min |
| 1 | "1h" | `GRAPH_DATA_1_INTERVAL_MS` 14575 | 145 cycles = 14.5 s | about 59.7 min |
| 2 | "4h" | `GRAPH_DATA_2_INTERVAL_MS` 58300 | 583 cycles = 58.3 s | about 3.99 h |

- The sample added each 100 ms is `getEditableNumber(source, true)`, so it is already converted to mph, F or Wh/mi when those modes are on.
- `GRAPH_MAX_POINTS` is 247; the ring buffer wastes one slot (`start_valid == end_valid` means empty or full).

_Source: `firmware/common/include/screen.h:149-162`; `firmware/common/src/screen.c` `rt_graph_process()` (2375-2447), `updateGraphData()` (2259)_

### Requirement: Graph point storage and range tracking
The display SHALL store each new point in the ring buffer, drop the oldest point when the buffer is full, and track maximum and minimum backup values per scale.

#### Scenario: Overflow
- **WHEN** the buffer becomes full
- **THEN** `start_valid` advances and the dropped point is removed
- **AND** if the dropped point equals `max_val_bck`, the maximum is recomputed over all points, starting from 0
- **AND** else if the dropped point equals `min_val_bck`, the minimum is recomputed starting from `points[0]`

**Quirk:** The recomputation uses `else if`, so when both max and min are dropped at once only the max is recomputed; the max search starts at 0, so negative data cannot set it. `FilterSquare` (value × 2) exists but no graph uses it (all use `FilterDefault`).

#### Scenario: First sample
- **WHEN** `first_time_set_default_values_maxmin` is 0
- **THEN** `max_val_bck` and `min_val_bck` are set to the first filtered value
- **AND** every later point updates both backup values

_Source: `firmware/common/src/screen.c` `updateGraphData()` (2259-2372); `GraphData` in screen.h_

### Requirement: Graph vertical range modes
The display SHALL set the graph vertical range from the data and the configured range according to `graph_auto_max_min_t`, and SHALL never clip data to the configured range.

#### Scenario: AUTO
- **WHEN** `auto_max_min` is `GRAPH_AUTO_MAX_MIN_AUTO` (0)
- **THEN** `max_val = max_val_bck` and `min_val = min_val_bck`

#### Scenario: MANUAL and SEMI_AUTO
- **WHEN** `auto_max_min` is MANUAL (1) or SEMI_AUTO (2)
- **THEN** `max_val = max(max_val_bck, graph_vars->max)` and `min_val = min(min_val_bck, graph_vars->min)`
- **AND** in SEMI_AUTO, `thresholds()` rewrites `graph_vars->max/min` every 100 ms from runtime limits (see "Threshold values by variable")

**Quirk:** `graph_vars->max/min` are in SI units while imperial data are already converted, so in imperial mode the comparison mixes units.

#### Scenario: Defaults
- **WHEN** EEPROM defaults are used
- **THEN** wheelSpeed is MANUAL with max 350 and min 0 (35.0 km/h)
- **AND** motorEfficiency, motorTemp and pwmDuty are SEMI_AUTO
- **AND** cadence, humanPower, batteryPower, batteryPowerUsage, batteryVoltage, batteryCurrent, motorCurrent, batterySOC, motorErps and motorFOC are AUTO

_Source: `firmware/common/src/screen.c` `updateGraphData()` (2355-2372); `firmware/common/src/eeprom.c:253-270`; `firmware/common/include/screen.h` `graph_auto_max_min_t`_

### Requirement: Graph horizontal scale
The display SHALL show each graph on one of three time scales or on AUTO, and SHALL switch AUTO graphs to a longer scale when a shorter buffer becomes full.

#### Scenario: Configuration values
- **WHEN** `x_axis_scale_config` is read
- **THEN** 0 = 15M, 1 = 1H, 2 = 4H, 3 = AUTO (`graph_x_axis_scale_config_t`)
- **AND** a fixed value selects data scale 0, 1 or 2; AUTO starts at scale 0 (15M) after boot

#### Scenario: Auto switch
- **WHEN** the scale-0 buffer overflows
- **THEN** `g_xAxisReferenceScale |= 1`; when the scale-1 buffer overflows, `|= 2`
- **AND** AUTO graphs move to 4H if bit 2 is set, else to 1H if bit 1 is set, and `g_changeXAxisTrigger` is set

#### Scenario: Defaults
- **WHEN** EEPROM defaults are used
- **THEN** AUTO is set for wheelSpeed, motorEfficiency, cadence, batteryPower, batteryVoltage, batteryCurrent, motorCurrent, motorErps, pwmDuty and motorFOC
- **AND** 15M is set for batteryPowerUsage and motorTemp
- **AND** humanPower and batterySOC have no explicit default (0 = 15M)

_Source: `firmware/common/src/screen.c` `updateGraphData()`, `graphLabelAxisCustomize()` (1356); `firmware/common/src/eeprom.c:273-297`; `firmware/common/include/screen.h:187-189`_

### Requirement: Graph x-axis load quirk
The display SHALL restore each graph x-axis configuration from EEPROM at boot, with a copy error in the battery power usage block.

#### Scenario: Normal load pattern
- **WHEN** EEPROM data is loaded
- **THEN** for each graph `x_axis_scale_config` is set from the stored value, `x_axis_scale` is set to 15M, and then to the stored value when it is not AUTO

#### Scenario: Battery power usage block
- **WHEN** the battery power usage graph is loaded (`eeprom.c:803`)
- **THEN** the line assigns the battery power usage value to `batteryPowerGraph.rw->graph.x_axis_scale_config` instead of `batteryPowerUsageGraph`
- **AND** the battery power graph keeps its runtime scale but its config becomes the battery power usage value (default 15M), and that wrong value is saved back
- **AND** the battery power usage graph config stays at its RAM value 0 (15M), so that graph starts at 15M whatever is stored

_Source: `firmware/common/src/eeprom.c` (lines 736-868, copy error at 803, save at 1132-1192)_

### Requirement: Graph geometry
The display SHALL draw each graph with a fixed pixel geometry derived from its layout box.

#### Scenario: Plot area
- **WHEN** `renderGraph()` runs for the 320 × 136 graph box
- **THEN** `graphXmin = x + 1 + 4 × (char_width + char_h_space)`, `graphYmin = y + height − 1`, `graphYmax = y + label_font_height + 12` (`GRAPH_GRAPH_LABEL_OFFSET`)
- **AND** `graphXmax` is capped to `graphXmin + 247`, so each point uses one pixel column
- **AND** the y position of a point is `map(value, min_val, max_val, 0, graphYmin − graphYmax)`
- **AND** the label, y-axis value and x-axis fonts are `SMALL_TEXT_FONT` (FONT_10X16)

_Source: `firmware/common/src/screen.c` `renderGraph()` (1766-1830), `graphScaleY()`; `firmware/common/include/screen.h:149-162`_

### Requirement: Graph axes and labels
The display SHALL draw the graph name, axes, the scale label and the y-axis minimum and maximum, and SHALL omit one y label when the range has zero height.

#### Scenario: Static parts
- **WHEN** the graph is dirty or any `g_graphs_ui_update[]` flag is set
- **THEN** the source label is centered above the graph in `LABEL_COLOR`, the vertical axis is drawn in `GRAPH_COLOR_AXIS` (`MAIN_SCREEN_FIELD_LABELS_COLOR`), and the horizontal axis in C_DIM_GRAY
- **AND** the x-axis scale text is "15" at x = `SCREEN_WIDTH − 1`, "1h" or "4h" at x = `SCREEN_WIDTH` (right aligned), at y = `graphYmin − 10 − 2`
- **AND** while x-axis customizing, the text for AUTO is "au" and the text blinks

#### Scenario: Y labels
- **WHEN** `min_val` equals `max_val`
- **THEN** the minimum label is omitted if `min_val > 0`, otherwise the maximum label is omitted
- **AND** the maximum is drawn right-aligned at `graphYmax`, the minimum at `graphYmin − char_height`, in a 4-character wide column
- **AND** nothing is drawn while `max_val` is INT32_MIN or `min_val` is INT32_MAX (no data)

**Quirk:** `graphLabelAxis()` passes `max_val` and `min_val` through `convertToImperialIfNeeded()` (Fahrenheit switched off for the call). The data are already converted, so in imperial mode speed and Wh/km labels may be converted a second time. They are correct only when the value comes from the SI `graph_vars` range. **[UNVERIFIED]** Not run on a device.

_Source: `firmware/common/src/screen.c` `graphLabelAxis()` (1460), `graphLabelAxisCustomize()` (1356)_

### Requirement: Graph bar colors
The display SHALL draw each sample as a vertical bar in blue, with a white contour and a color that follows the warning and error thresholds of the source.

#### Scenario: Normal zones
- **WHEN** thresholds are not inverted (error ≥ warn) and `delta = (error − warn) / 2`
- **THEN** the bar is `GRAPH_COLOR_NORMAL` (C_BLUE) below `warn − delta`, blends blue to yellow up to `warn`, is `GRAPH_COLOR_WARN` (C_YELLOW) up to `error − delta`, blends yellow to red up to `error`, and is `GRAPH_COLOR_ERROR` (C_RED) from `error`
- **AND** `GRAPH_COLOR_ACCENT` (C_WHITE) draws a contour between adjacent samples

#### Scenario: Inverted zones
- **WHEN** the error threshold is below the warning threshold (battery voltage, battery SOC, efficiency)
- **THEN** the values are swapped and the bar is red up to the lower value, blends red to yellow over `delta`, is yellow up to the upper value, blends yellow to blue over the next `delta`, and is blue above
- **AND** the bar is blue when `min_val == max_val` or when both thresholds are -1 and the `auto_thresholds` pointer is NULL

_Source: `firmware/common/src/screen.c` `graphDrawPoints()` (1567-1760); `GRAPH_COLOR_*` in `firmware/common/include/screen.h:149-162`_

### Requirement: Graph redraw and shared state
The display SHALL redraw a graph only when it is dirty or when a new data point was added, and SHALL share some drawing state between all graphs.

#### Scenario: Redraw triggers
- **WHEN** `renderGraph()` is called
- **THEN** it returns without drawing unless the field is dirty or one of `g_graphs_ui_update[0..2]` is set
- **AND** while the graph is customized, `blink = true` makes it blank and redraw on each blink phase (300 ms)

**Quirk:** The variables `end_valid_overflow`, `y_previous` and the last-label statics (`max_val_pre`, `min_val_pre`) are `static` in the drawing functions, so they are shared by all graphs. Draw artifacts after a graph change are possible **[UNVERIFIED]**.

_Source: `firmware/common/src/screen.c` `renderGraph()` (1766), `graphDrawPoints()` (1567), `graphLabelAxis()` (1460)_

### Requirement: Graph and variable menu titles
The display SHALL expose graph and threshold settings for 10 variables through the top-level "Variables" menu, and the four other variables SHALL keep their EEPROM defaults.

#### Scenario: Menu item titles
- **WHEN** the user opens "Variables" (mechanics and ranges belong to `config-menus`)
- **THEN** the sub-menus are "Speed", "Efficiency", "Cadence", "human power", "motor power", "batt voltage", "batt current", "battery SOC", "motor temp", "motor speed"
- **AND** each has the items "Graph auto max min" (enum "auto", "man", plus "semi" for Speed, Efficiency, motor power, batt voltage, batt current, motor temp), "Graph max", "Graph min", "Thresholds" (enum "disabled", "manual", "auto"; human power only "disabled", "manual"), "Max threshold", "Min threshold"

#### Scenario: Variables without menu
- **WHEN** the variable is battery power usage (Wh/km), motor current, motor pwm or motor foc
- **THEN** its menu is commented out in `configscreen.c` and its graph and threshold settings can only change through the EEPROM defaults

#### Scenario: Other field related menu titles
- **WHEN** the user opens the display menu
- **THEN** "Clock field" ("disable", "clock", "batt SOC %", "batt volts") sets `ui8_time_field_enable`, "Units" ("SI", "Imperial") sets `ui8_units_type`, and the temperature "Units" ("auto", "celsius", "farenheit") sets `ui8_screen_temperature`
- **AND** the SOC menu items "Text 1", "Text 2", "Text 3" ("disable", "SOC %", "volts", "distance") set `ui8_battery_soc_enable_array`
- **AND** there is no menu that assigns a field to a slot; this is done only in customizing mode

_Source: `firmware/common/src/configscreen.c` `variablesMenus` (411-560), `displayMenus`, `batterySOCMenus`, `motorTempMenus`_

### Requirement: Unit mode flags
The display SHALL keep four conversion flags and SHALL recalculate them from `ui8_units_type` and the temperature settings when the user leaves the configuration menu and at load.

#### Scenario: Flag values
- **WHEN** `set_conversions()` runs
- **THEN** `screenConvertMiles`, `screenConvertPounds` and `screenConvertWhPerMiles` equal `ui8_units_type != 0`
- **AND** `screenConvertFarenheit` is false when `ui8_optional_ADC_function` is NOT_IN_USE or THROTTLE_CONTROL
- **AND** with TEMPERATURE_CONTROL it follows `ui8_screen_temperature`: AUTO equals the miles flag, CELSIUS is false, FARENHEIT is true
- **AND** all four flags start false

_Source: `firmware/common/src/mainscreen.c` `set_conversions()` (718); `firmware/common/src/screen.c:575-584`; callers `eeprom.c:528, 1329`, `configscreen.c:654, 664`_

### Requirement: Unit conversion rules
The display SHALL convert a field value when the unit string of the field matches a unit that has an active flag, using integer arithmetic.

#### Scenario: Conversion formulas
- **WHEN** a flag is active and the field unit string matches
- **THEN** the value (`num`) is converted as follows

| Quantity | Unit match | To imperial | From imperial |
|---|---|---|---|
| Speed, distance | "kph" or "km" (case-insensitive) | `num × 100 / 161` | `num × 161 / 100` |
| Temperature | "C" (case-sensitive) | `32 + num × 9 / 5` | `(num × 100) / 180 − 32` |
| Mass | "kg" | `num × 220 / 100` | `num × 100 / 220` |
| Consumption | "Wh/km" | `num × 161 / 100` | `num × 100 / 161` |

- The conversion of display values is in `getEditableNumber(field, true)`; the menu editors use `convertToImperialIfNeeded()`, `convertFromImperialIfNeeded()` and `setEditableNumber()`.
- Results are integers, so speed 25.3 km/h (253) becomes 157, shown as "15.7" mph.

**Quirk:** The temperature "from imperial" formula is not the inverse of the "to imperial" formula (the exact inverse is `(val − 32) × 5 / 9`).

**Quirk:** `convertFromImperialIfNeeded()` compares the unit with the typo "Kw/km", so Wh/km values are never converted back there. `getEditableNumber()` matches "Wh/km" case-insensitively, but `convertToImperialIfNeeded()` and `setEditableNumber()` match it case-sensitively.

_Source: `firmware/common/src/screen.c` `getEditableNumber()` (601), `convertUnits()` (641), `convertToImperialIfNeeded()` (680), `convertFromImperialIfNeeded()` (699, typo at 713), `setEditableNumber()` (720)_

### Requirement: Unit labels
The display SHALL show imperial labels for Wh per distance fields, and SHALL change them when the unit setting changes.

#### Scenario: Label rewrite
- **WHEN** `update_battery_power_usage_label()` runs (`screen_init()` and `configExit()`)
- **THEN** with `ui8_units_type == 0` the labels are "Wh/km", "A Wh/km", "B Wh/km" (slot fields 22, 25, 26) and "Wh/km" (graph)
- **AND** otherwise they are "Wh/mi", "A Wh/mi", "B Wh/mi" and "Wh/mi"

#### Scenario: Unit text helper
- **WHEN** `getUnits()` returns a unit for a converted field
- **THEN** it returns "mph" (kph), "mi" (km), "F" (C), "lb" (kg) or "Wh/mi" (Wh/km)
- **AND** slots never draw this text (see "Slot label and value rendering")

_Source: `firmware/common/src/screen.c` `update_battery_power_usage_label()` (2463), `getUnits()` (813)_

### Requirement: Threshold color gate and wiring
The display SHALL color a numeric field by its thresholds only when its `auto_thresholds` pointer is not NULL, and SHALL wire that pointer for 14 field objects in `screen_init()`.

#### Scenario: Gate test
- **WHEN** `renderEditable()` runs
- **THEN** it computes `auto_thresholds != FIELD_THRESHOLD_DISABLED` on the pointer member itself, which is a NULL check and does not read the configured mode
- **AND** a non-NULL pointer leads to `getEditableColor()`, which returns C_WHITE when either threshold is -1

#### Scenario: Wired fields
- **WHEN** `screen_init()` runs
- **THEN** the pointers of the following fields point into `g_vars[Vars*]`: speed, efficiency, cadence, human power, motor power, Wh/km, batt voltage, batt current, motor current, battery SOC, motor temp, motor speed, motor pwm, motor foc
- **AND** odometer and trip fields are not wired (the code is commented out) and always show white
- **AND** `thresholds()` writes NULL (`FIELD_THRESHOLD_DISABLED`) to `batteryPowerUsageField` and its graph source every 100 ms, so Wh/km is never colored

_Source: `firmware/common/src/screen.c` `screen_init()` (2489-2580), `renderEditable()` (1208); `firmware/common/src/mainscreen.c:917-922`; `g_vars` in screen.h:509_

### Requirement: Threshold color zones
The display SHALL color a slot value white, blend it to yellow and red as the value nears the thresholds, and SHALL use C_RED (0xF800) at or above the error threshold.

#### Scenario: Normal order (error ≥ warn)
- **WHEN** `delta = (error − warn) / 2` and the value is `val` (both thresholds pass through `convertToImperialIfNeeded`)
- **THEN** `val < warn − delta` is white, up to `warn` blends white to yellow (blue 0x1F to 0), up to `error − delta` is yellow (C_YELLOW 0xFFE0), up to `error` blends yellow to red (green 0x3F to 0), and `val ≥ error` is red

#### Scenario: Inverted order (error < warn)
- **WHEN** the thresholds are swapped (battery voltage, battery SOC, efficiency)
- **THEN** `val ≤ warn` is red, up to `warn + delta` blends red to yellow, up to `error` is yellow, and above `error` the value is white
- **AND** the yellow to white step has no gradient: `map()` gets reversed input limits and returns yellow for `val < error + delta` and white at `error + delta`

#### Scenario: Color change repaint
- **WHEN** the color differs from `previous_color`
- **THEN** the field is marked dirty and redrawn

_Source: `firmware/common/src/screen.c` `getEditableColor()` (978-1096), `renderEditable()` (1208-1218); `firmware/common/src/utils.c` `map()` (34)_

### Requirement: Threshold values by variable
The display SHALL recalculate the warning and error thresholds and the SEMI_AUTO graph range of 13 variables every 100 ms in `thresholds()`, for both the slot field and its graph source.

#### Scenario: AUTO and SEMI_AUTO rules
- **WHEN** `thresholds()` runs (non-SW102 builds) and the mode is AUTO (2)
- **THEN** the values are as in the table (error / warn), and SEMI_AUTO sets the graph range shown in the last column

| Variable | AUTO error / warn | SEMI_AUTO graph range |
|---|---|---|
| Wheel speed | `ui16_wheel_max_speed_x10` / max − max/5 | max = `ui16_wheel_max_speed_x10`, min 0 |
| Efficiency (own mode `ui8_motor_efficiency_auto_thresholds`) | 60 / 68 | max 100, min 0 |
| Cadence | 120 / 100 if `ui8_torque_sensor_calibration_feature_enabled`, else 92 / 83 | none |
| Human power | no AUTO (MANUAL only) | none |
| Motor power | limit − limit/50 / limit − limit/10; limit = `ui16_street_mode_power_limit` if `rt_vars.ui8_street_mode_enabled`, else `ui16_motor_power_limit` | max = limit, min 0 |
| Battery voltage | `ui16_battery_low_voltage_cut_off_x10` / (t×10 + t×10/20)/10 (5% above) | min = cut-off, max = min (range grows with data) |
| Battery current | `ui8_battery_max_current × 10` / 90% of it | max = `ui8_battery_max_current × 10`, min 0 |
| Motor current | `ui8_motor_max_current × 10` / 90% of it | max = `ui8_motor_max_current × 10`, min 0 |
| Battery SOC | 10 / 25 | none |
| Motor temp | `ui8_motor_temperature_max_limit_value` / `ui8_motor_temperature_min_limit_value` | max = max limit value, min 0 |
| Motor speed (ERPS) | 550 / 495 | none |
| PWM duty | 100 / 96 | max 100, min 0 |
| Motor FOC | 14 / 12 | none |

#### Scenario: MANUAL and DISABLED
- **WHEN** the mode is MANUAL (1)
- **THEN** the values are copied from `*config_error_threshold` and `*config_warn_threshold` (`g_vars`, loaded from EEPROM)
- **AND** for efficiency DISABLED (0) sets error 100 and warn 99; for the other variables DISABLED writes nothing (there is no `else` branch)

_Source: `firmware/common/src/mainscreen.c` `thresholds()` (915-1152), called at line 908_

### Requirement: Threshold defaults
The display SHALL start with the threshold modes and manual values below when EEPROM defaults are used.

#### Scenario: Default modes
- **WHEN** EEPROM defaults are used (`eeprom.c:272-297`)
- **THEN** wheel speed is MANUAL with error 350 and warn 300 (35.0 and 30.0 km/h)
- **AND** cadence, motor power, Wh/km, batt voltage, batt current, motor current, motor temp, motor speed, motor pwm and motor foc are AUTO (Wh/km has no AUTO rule in `thresholds()`, so this default has no effect)
- **AND** human power and battery SOC are not set in the initializer, so they are DISABLED (0)
- **AND** efficiency uses `DEFAULT_VALUE_MOTOR_EFFICIENCY_AUTO_THRESHOLDS` (2 = AUTO), with manual error 58 and warn 68 (`eeprom.h:458-460`)

_Source: `firmware/common/src/eeprom.c:272-297`; `firmware/common/include/eeprom.h:458-460`_

### Requirement: Threshold quirks
The display SHALL keep the last threshold values when a variable is switched to DISABLED, and SHALL compare stored thresholds without regard to the menu scale.

#### Scenario: Stale thresholds after DISABLED
- **WHEN** a variable (other than efficiency) is switched from AUTO or MANUAL to DISABLED without a reboot
- **THEN** its last error and warn values stay in RAM and the colors keep working until power cycle **[UNVERIFIED]** (from code reading; not run on a device)
- **AND** at boot with DISABLED the values are -1 and the field is white

#### Scenario: Motor temperature MANUAL copy error
- **WHEN** motor temp thresholds are MANUAL
- **THEN** the graph source gets its error threshold from `config_error_threshold` in the first assignment and from `*config_warn_threshold` in the second (`motorTempFieldGraph...error_threshold = *config_warn_threshold`), so the graph warn value is never written and its error value equals the warn setting

#### Scenario: Menu scale versus compared value
- **WHEN** the threshold menu of cadence, human power, SOC, motor temp or motor speed shows a value with `.div_digits = 1`
- **THEN** the stored raw value is compared directly with the unscaled variable, so the effective threshold is 10 times the menu number **[UNVERIFIED]** (code reading only; the `config-menus` capability owns the menu ranges)

_Source: `firmware/common/src/mainscreen.c` `thresholds()` (915-1152, motor temp at 1100-1105); `firmware/common/src/configscreen.c` `variablesMenus`_

### Requirement: Placeholder and no-data display
The display SHALL show raw values, including 0, when data are not available, and SHALL NOT show a "--" placeholder in any catalogue field or graph.

#### Scenario: No data
- **WHEN** the motor link is silent, the motor temperature ADC is not in use, or graph data are not yet collected
- **THEN** numeric fields show the last or zero value (for example "0" or "0.0")
- **AND** the graph shows no y labels and no bars until the first point (`max_val` INT32_MIN, `min_val` INT32_MAX, `start_valid == end_valid`)
- **AND** no "--" text exists in the code paths reviewed

_Source: `firmware/common/src/screen.c` `graph_init()` (2449), `graphDrawPoints()` (1567), `renderEditable()`_

### Requirement: Out-of-scope fixed fields
The display SHALL keep other fixed main-screen fields (assist level, wheel speed integer and decimal, alternate field, SOC text field, clock field, warning field, battery bar) outside this capability.

#### Scenario: Cross-reference
- **WHEN** a behavior belongs to those fixed fields
- **THEN** it is specified in `screens-navigation`
- **AND** the only shared item here is `fieldAlternate` (`MAX_ALTERNATE_USAGE_STR_LEN` 10), which is defined with the fields but is not a catalogue value
- **AND** `socField` uses `ui8_battery_soc_enable_array[g_showNextScreenIndex]` (0 none, 1 "%3d%%" SOC, 2 volts "%u.%1uV", 3 distance) and `timeField` uses `ui8_time_field_enable` (0 none, 1 clock, 2 SOC, 3 volts); defaults are [1, 3, 2] and 1

_Source: `firmware/common/src/mainscreen.c` `battery_soc()` (1462), `time()` (1494); `firmware/common/include/eeprom.h:286-289`_

## Known gaps and uncertainties

- The Endless Sphere forum thread was not consulted. Only the code was used.
- **[UNVERIFIED]** Pixel positions, colors and blink behavior were read from code only; nothing was run on a device.
- **[UNVERIFIED]** The `FIELD_READONLY_UINT` initializer result (fourth argument stored in `div_digits`) was tested with a host compiler on a reduced struct, not with the target toolchain.
- **[UNVERIFIED]** Division by zero behavior on the target (trip Wh/km, human-power term of the efficiency loss) was not checked.
- **[UNVERIFIED]** The runtime effect of the unguarded pointer writes in the customizing stop path (`g_curCustomizingField`, `g_CustomizingGraphXAxis`) was not traced on a device.
- The format handling of `%k` and `%m` in the `socField` distance text was not located.
- The `min_threshold` member of the graph `Field` is not read by any code found.
- The Wh/km timeout comment ("2 minutes") does not match the 60 s the code gives.
- The 850C build differs in the customizing button events (see "Customizing mode entry"); no other field difference was found for the 850C.
- The assist-level-0 gate and the M long click mapping for the 860C should be cross-checked with `buttons-hotkeys`.
- The motor temperature reading path for TMP36 and the ADC modes is summarized from `state.c` only.
