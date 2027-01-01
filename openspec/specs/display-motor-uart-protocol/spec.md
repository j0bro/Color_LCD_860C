# Display-Motor UART Protocol Specification

## Purpose
Baseline of the display side of the UART protocol between the 860C/850C display (this repository) and the TSDZ2 motor controller (sibling fork `j0bro/TSDZ2-Smart-EBike-860C`): link parameters, frame envelope, CRC, frame types, byte offsets, bit fields, scaling, direction, and the initialization handshake as implemented by the display firmware. It documents as-built behavior for the 860C build (`-DDISPLAY_860C`, `_V12`, `_V13`) and must stay byte-for-byte comparable with the motor-side spec.

## Conventions
- Offsets are 0-based byte indexes inside the complete frame (offset 0 = start byte). Bits are numbered b0 (LSB) to b7 (MSB). `LEN` is the value of the length byte at offset 1.
- "TX" = display to motor, "RX" = motor to display. Multi-byte integers are little-endian unless stated otherwise.
- All physical values on the wire are metric (km/h, mm, degrees C). Conversion to miles or Fahrenheit is done only at presentation time (`screenConvertMiles`, `screenConvertFarenheit` set in `firmware/common/src/mainscreen.c` `set_conversions()`).
- Source of truth is display code only. Motor-side behavior is never inferred; such statements are tagged **[UNVERIFIED]**.
- `rt_vars` / `ui_vars` are the display's real-time and UI copies of state (`firmware/common/include/state.h`).

## Requirements

### Requirement: Serial link parameters
The display SHALL communicate with the motor over USART1 at 19200 baud, 8 data bits, no parity, 1 stop bit, no hardware flow control, using PA9 as TX and PA10 as RX, with TX driven by DMA1 channel 4 and RX driven by the RXNE interrupt.

#### Scenario: USART1 configuration
- **WHEN** `usart1_init()` runs during start-up (called from `main()` after `systick_init()` and before `eeprom_init()`, `timer4_init()` and `screen_init()`)
- **THEN** USART1 is configured `USART_BaudRate = 19200`, `USART_WordLength_8b`, `USART_StopBits_1`, `USART_Parity_No`, `USART_HardwareFlowControl_None`, mode Rx+Tx
- **AND** PA10 (`USART1_RX__PIN`) is `GPIO_Mode_IN_FLOATING` and PA9 (`USART1_TX__PIN`) is `GPIO_Mode_AF_PP`
- **AND** the USART1 IRQ preemption priority is `USART1_INTERRUPT_PRIORITY` = 3 (sub-priority 1), while the 100 ms timer that drives protocol processing (TIM4) uses `TIM4_INTERRUPT_PRIORITY` = 5
- **AND** the same pins and settings apply to all 860C and 850C build variants

_Source: `firmware/860C_850C/src/usart1.c` `usart1_init()`; `firmware/860C_850C/src/pins.h` (`USART1_TX__PIN`, `USART1_RX__PIN`); `firmware/860C_850C/src/main.h` (priorities); `firmware/860C_850C/src/main.c` `main()`._

#### Scenario: Probable zero-byte burst at start-up
- **WHEN** `usart1_init()` enables `DMA1_Channel4` (buffer size `UART_NUMBER_DATA_BYTES_TO_SEND` = 88, memory = the still all-zero TX buffer) and then calls `USART_DMACmd(USART1, USART_DMAReq_Tx, ENABLE)`
- **THEN** **[UNVERIFIED on hardware, Likely]** the STM32F1 DMA issues its first transfer immediately, so 88 bytes of 0x00 (about 46 ms at 19200 baud) leave the TX pin before the first real frame
- **AND** a receiver that waits for start byte 0x59 ignores them

### Requirement: Display initiates all traffic except ALIVE
The display SHALL send the FIRMWARE_VERSION, CONFIGURATIONS, STATUS and PERIODIC frames on its own 100 ms schedule and SHALL expect the ALIVE frame from the motor without having sent anything in that phase.

#### Scenario: ALIVE phase sends nothing
- **WHEN** `g_motor_init_state` is `MOTOR_INIT_GET_MOTOR_ALIVE` or `MOTOR_INIT_WAIT_MOTOR_ALIVE`
- **THEN** `motor_init()` only counts down a timeout and the display transmits no frame (`FRAME_TYPE_ALIVE` is never passed to `rt_send_tx_package()`)
- **AND** the ALIVE frame must therefore be produced by the motor unsolicited **[UNVERIFIED on the motor side: when and how often]**

#### Scenario: Protocol processing cadence
- **WHEN** TIM4 fires (`TIM4_IRQHandler`; period 10000 counts, prescaler 1280 on a 128 MHz timer clock = 100 ms)
- **THEN** `rt_processing()` runs `communications()` first (RX parsing and, in READY state, the PERIODIC TX) and `motor_init()` second
- **AND** a frame received in a tick can therefore change the handshake state and trigger the next TX in the same tick

_Source: `firmware/common/src/state.c` `rt_processing()`, `communications()`, `motor_init()`; `firmware/860C_850C/src/timers.c` `TIM4_IRQHandler()`, `timer4_init()`._

### Requirement: Frame envelope
The display SHALL use one frame envelope in both directions: start byte, length byte, type byte, payload, and a 16-bit CRC, where the length byte equals the total frame length minus 2 and the CRC occupies the last two bytes.

#### Scenario: Envelope layout
- **WHEN** any frame is built (TX) or accepted (RX)
- **THEN** the layout is:

| Offset | Size | Field | TX (display to motor) | RX (motor to display) |
|---|---|---|---|---|
| 0 | 1 | Start byte | `0x59` ('Y') | `0x43` ('C') |
| 1 | 1 | `LEN` | bytes before the CRC = total length - 2 (`crc_len` in `rt_send_tx_package`) | same meaning (CRC is read at offsets `LEN` and `LEN+1`) |
| 2 | 1 | Frame type | `frame_type_t` | `frame_type_t` |
| 3 .. LEN-1 | LEN-3 | Payload | type specific | type specific |
| LEN | 1 | CRC low byte | `crc & 0xFF` | compared with computed CRC low byte |
| LEN+1 | 1 | CRC high byte | `crc >> 8` | compared with computed CRC high byte |

- **AND** total frame length = `LEN + 2`; the TX call passes `ui8_usart1_tx_buffer[1] + 2` as byte count
- **AND** the minimum TX `LEN` is 3 (5-byte frame: start, `LEN`, type, CRC low, CRC high)

_Source: `firmware/common/src/state.c` `rt_send_tx_package()` (lines 193-550); `firmware/860C_850C/src/usart1.c` `USART1_IRQHandler()`._

### Requirement: CRC-16 over start byte, length and payload
The display SHALL compute the frame CRC as CRC-16/MODBUS (init 0xFFFF, reflected polynomial 0xA001, bitwise, no final XOR) over offsets 0 to LEN-1 inclusive and SHALL transmit it low byte first.

#### Scenario: Algorithm
- **WHEN** `crc16(byte, &crc)` is applied to each covered byte starting from `crc = 0xFFFF`
- **THEN** per byte: `crc ^= byte;` then 8 times `if (crc & 1) crc = (crc >> 1) ^ 0xA001; else crc >>= 1;`
- **AND** the same function is used for TX and RX

#### Scenario: Reference vectors computed with the repository crc16()
- **WHEN** the short TX frames are built
- **THEN** the complete bytes are:

| Frame | Bytes (hex) |
|---|---|
| TX type 0 (ALIVE, never sent by the display; shown for reference only) | `59 03 00 A1 23` |
| TX type 1 (STATUS request) | `59 03 01 60 E3` |
| TX type 4 (FIRMWARE_VERSION request) | `59 03 04 A0 E0` |

- **AND** an illustrative RX frame that the display would accept (not claimed to be what the motor sends): `43 07 04 00 00 15 34 96 F4` (type 4, error states 0x00, version 0.21.52)

_Source: `firmware/common/src/utils.c` `crc16()`; vectors produced by compiling that function with a small harness._

### Requirement: Frame type identifiers
The display SHALL use the numeric frame types ALIVE=0, STATUS=1, PERIODIC=2, CONFIGURATIONS=3 and FIRMWARE_VERSION=4 in byte 2 of every frame.

#### Scenario: Type table with direction and size
- **WHEN** the display builds or parses a frame
- **THEN** the following applies:

| Type | Name (`frame_type_t`) | TX display to motor | RX motor to display |
|---|---|---|---|
| 0 | `FRAME_TYPE_ALIVE` | never sent | accepted only while state is `MOTOR_INIT_WAIT_MOTOR_ALIVE`; payload not read |
| 1 | `FRAME_TYPE_STATUS` | 5-byte poll (`LEN` = 3), no payload | payload offset 3 = motor init status; decoded in the two configuration-wait states and in READY |
| 2 | `FRAME_TYPE_PERIODIC` | 15 bytes (`LEN` = 13), sent every 100 ms in READY | fields up to offset 26 are read (so `LEN` must be 27, 29 bytes, for all of them to be valid); decoded only in READY |
| 3 | `FRAME_TYPE_CONFIGURATIONS` | 88 bytes (`LEN` = 86) | never decoded (a received type 3 frame is ignored) |
| 4 | `FRAME_TYPE_FIRMWARE_VERSION` | 5-byte request (`LEN` = 3), no payload | payload offsets 3-6 = error states, major, minor, patch; decoded in `MOTOR_INIT_WAIT_MOTOR_FIRMWARE_VERSION` and in READY |

- **AND** frames with any other type byte are CRC-checked and buffered but never acted on

_Source: `firmware/common/src/state.c` `frame_type_t` (lines 33-40), `rt_send_tx_package()`, `communications()`; `firmware/common/include/uart.h` (`UART_NUMBER_DATA_BYTES_TO_SEND` = 88, `UART_NUMBER_DATA_BYTES_TO_RECEIVE` = 29)._

### Requirement: Receive state machine
The display SHALL parse motor frames byte by byte in the USART1 interrupt with a three-state machine (wait for 0x43, take the length byte, collect LEN more bytes) and SHALL accept a frame only if its CRC matches.

#### Scenario: Accepted frame
- **WHEN** bytes `0x43`, `LEN`, then `LEN` further bytes (type, payload, CRC low, CRC high) arrive
- **THEN** the display computes CRC-16 over offsets 0 to LEN-1 and compares it with `(rx[LEN+1] << 8) | rx[LEN]`
- **AND** on a match, and only if `ui8_received_package_flag == 0`, it sets `ui8_received_package_flag = 1` and copies `LEN + 2` bytes to `ui8_rx_buffer`

#### Scenario: Rejected or dropped frame
- **WHEN** the CRC does not match, or a previous valid frame has not yet been consumed by `communications()`
- **THEN** the frame is silently discarded (no error flag, no counter) and the state machine returns to waiting for 0x43

#### Scenario: Robustness gaps
- **WHEN** the length byte is larger than 27, or a byte is lost in the middle of a frame
- **THEN** **Quirk:** there is no range check on `LEN` (the static `ui8_rx[29]` and `ui8_rx_buffer[29]` would be overrun for LEN > 27) and there is no inter-byte timeout
- **AND** after a lost byte the machine keeps collecting `LEN` bytes (swallowing the start of the next frame) and resynchronizes only after the CRC fails
- **AND** on a USART overrun error the ISR reads `USART1->DR` and returns without parsing; the TXE interrupt is disabled when seen

_Source: `firmware/860C_850C/src/usart1.c` `USART1_IRQHandler()`, `usart1_get_rx_buffer()`, `usart1_received_package()`, `usart1_reset_received_package()`; `firmware/860C_850C/src/uart.c` `uart_get_rx_buffer_rdy()`._

### Requirement: Receive hand-over to the protocol layer
The display SHALL poll for a received frame once per 100 ms tick and SHALL process at most one motor frame per tick.

#### Scenario: One frame per tick
- **WHEN** `communications()` calls `uart_get_rx_buffer_rdy()`
- **THEN** it returns the shared buffer and immediately clears `ui8_received_package_flag`, so the ISR may overwrite the buffer while it is being parsed (**Quirk:** no double buffering)
- **AND** if the motor sends more than one valid frame per tick, later frames are dropped while the flag is still set

_Source: `firmware/860C_850C/src/uart.c` `uart_get_rx_buffer_rdy()`; `firmware/common/src/state.c` `communications()`._

### Requirement: Transmit buffer and DMA transfer
The display SHALL build every TX frame in one shared static 88-byte buffer and SHALL start a DMA transfer of `LEN + 2` bytes, except while simulating a motor.

#### Scenario: Buffer persistence
- **WHEN** a frame is built
- **THEN** only the offsets written by that frame type are updated; all other offsets keep the value left by earlier frames (the buffer is zero-initialised at boot)
- **AND** the DMA channel is disabled, its counter set to `LEN + 2` and re-enabled without checking that a previous transfer has finished
- **AND** at 19200 baud 8N1 an 88-byte frame takes about 46 ms, a 15-byte frame about 8 ms and a 5-byte frame about 3 ms (derived, not measured)

#### Scenario: No TX while simulating
- **WHEN** `g_motor_init_state == MOTOR_INIT_SIMULATING`
- **THEN** the frame is built but `uart_send_tx_buffer()` is not called

_Source: `firmware/860C_850C/src/uart.c` `uart_get_tx_buffer()`, `uart_send_tx_buffer()`; `firmware/860C_850C/src/usart1.c` `usart1_start_dma_transfer()`; `firmware/common/src/state.c` end of `rt_send_tx_package()`._

### Requirement: Short request frames (STATUS and FIRMWARE_VERSION)
The display SHALL send the STATUS and FIRMWARE_VERSION requests as 5-byte frames with no payload.

#### Scenario: Bytes on the wire
- **WHEN** `rt_send_tx_package(FRAME_TYPE_STATUS)` or `rt_send_tx_package(FRAME_TYPE_FIRMWARE_VERSION)` runs
- **THEN** the bytes are `59 03 <type> <crc lo> <crc hi>`, i.e. exactly `59 03 01 60 E3` and `59 03 04 A0 E0`

_Source: `firmware/common/src/state.c` `rt_send_tx_package()` cases `FRAME_TYPE_STATUS`, `FRAME_TYPE_FIRMWARE_VERSION`._

### Requirement: CONFIGURATIONS frame layout (display to motor)
The display SHALL send configuration data in an 88-byte type-3 frame (`LEN` = 86) using the byte layout below; offsets not listed are never written and are always 0x00.

#### Scenario: Byte layout of TX type 3
- **WHEN** `rt_send_tx_package(FRAME_TYPE_CONFIGURATIONS)` runs
- **THEN** the frame is:

| Offset | Content | Display variable | Scaling / encoding |
|---|---|---|---|
| 0 | `0x59` | | start byte |
| 1 | `0x56` (86) | `crc_len` | `LEN` |
| 2 | `0x03` | | type |
| 3-4 | battery low-voltage cut-off | `rt_vars.ui16_battery_low_voltage_cut_off_x10` | u16 LE, 0.1 V units (menu 160-630, default 420) |
| 5-6 | wheel perimeter | `rt_vars.ui16_wheel_perimeter` | u16 LE, mm (menu 750-3000, default 2100) |
| 7 | battery max current | `rt_vars.ui8_battery_max_current` | A (menu 1-26, default 16) |
| 8 | feature flags | bit table in scenario "Byte 8 feature flags" | |
| 9 | reserved | | always 0 |
| 10 | startup boost torque factor | `rt_vars.ui16_startup_boost_torque_factor >> 1` | value / 2 as u8 (menu 1-500 %, default 300, so 150) |
| 11 | startup boost cadence step | `rt_vars.ui8_startup_boost_cadence_step` | menu 10-50, default 20 |
| 12 | limit MIN | depends on optional ADC function | scenario "Bytes 12-13" |
| 13 | limit MAX | depends on optional ADC function | scenario "Bytes 12-13" |
| 14 | motor acceleration adjustment | `rt_vars.ui8_motor_acceleration_adjustment` | % (menu 0-100, default 5) |
| 15 | motor deceleration adjustment | `rt_vars.ui8_motor_deceleration_adjustment` | % (menu 0-100, default 5; value 100 also sets the cadence-fast-stop flag, offset 80 b0) |
| 16-49 | unused | | never written, 0x00 |
| 50 | torque sensor offset adjustment | `rt_vars.ui8_adc_pedal_torque_offset_adj` | menu 0-34 (default 20); with torque-sensor calibration feature enabled it is `ui_vars.ui8_adc_pedal_torque_offset_adj * range / 160 + 1` |
| 51 | torque sensor range adjustment | `rt_vars.ui8_adc_pedal_torque_range_adj` | menu 0-40 (default 20) |
| 52 | torque sensor angle adjustment | `ui8_adc_pedal_torque_angle_adj_array[ui8_adc_pedal_torque_angle_adj_index]` | index 0-40 (default 20 gives 36); table below |
| 53 | torque calibration offset | `ui8_adc_torque_calibration_offset` | 6 (`ADC_TORQUE_SENSOR_CALIBRATION_OFFSET`), or with calibration feature `6 * range / 160 + 1` |
| 54 | torque middle offset | `ui8_adc_torque_middle_offset_adj` | 20 (`ADC_TORQUE_SENSOR_MIDDLE_OFFSET_ADJ`), or with calibration feature `20 * range / 160 + 1` |
| 55 | smooth start counter | `rt_vars.ui8_smooth_start_counter_set` | % (menu 0-100, default 35) |
| 56 | EEPROM version | `EEPROM_VERSION` | compile-time constant of the display EEPROM layout, currently `0x52` (`firmware/common/include/eeprom.h`) |
| 57 | battery overcurrent delay | `ui_vars.ui8_battery_overcurrent_delay` | menu enum 0 (disable), 1-5; default 2 (header comment "* 25ms") |
| 58 | b0 only | startup boost AUTO | 1 when `rt_vars.ui8_startup_boost_at_zero == 2`; b7-b1 = 0 |
| 59 | unused | | assignment commented out (`ui8_startup_assist_min_power`), 0x00 |
| 60 | extended boost multiplier | `rt_vars.ui8_extended_boost_multiplier` | menu 1-5, default 2 |
| 61 | extended boost threshold | `rt_vars.ui8_extended_boost_threshold` | menu 1-20, default 3 |
| 62 | power-based reference voltage | `rt_vars.ui8_power_based_reference_voltage` | V (menu 24-54, default 36) |
| 63 | extended boost ramp down | `rt_vars.ui8_extended_boost_ramp_down` | menu 1-5, default 3 |
| 64-75 | unused | | never written, 0x00 |
| 76-77 | torque ADC offset | `rt_vars.ui16_adc_pedal_torque_offset` | u16 LE raw ADC (default 150) |
| 78-79 | torque ADC range | `ui16_adc_pedal_torque_range` | u16 LE = `ui16_adc_pedal_torque_max - ui16_adc_pedal_torque_offset` (defaults 300 and 150) |
| 80 | feature flags 2 | bit table in scenario "Byte 80 feature flags" | |
| 81 | coast brake ADC | `rt_vars.ui8_coast_brake_adc` | menu 5-50, default 15 |
| 82 | lights configuration | `rt_vars.ui8_lights_configuration` | menu 0-8, default 0 |
| 83 | torque per ADC step x100 | `ui8_pedal_torque_per_10_bit_ADC_step_adv_x100` if the torque-sensor calibration feature is enabled, else `ui8_pedal_torque_per_10_bit_ADC_step_x100` | adv menu 20-50 (default 34); normal menu 20-120 (default 67) |
| 84 | torque sensor ADC threshold | `rt_vars.ui8_torque_sensor_adc_threshold` | menu 0-100 (1-100 in the short-label menu variant), default 20 |
| 85 | unused | | never written, 0x00 |
| 86 | CRC low | | |
| 87 | CRC high | | |

- **AND** the angle table for offset 52 is {160, 138, 120, 107, 96, 88, 80, 74, 70, 66, 63, 59, 56, 52, 50, 47, 44, 42, 39, 37, 36, 35, 34, 33, 32, 31, 30, 29, 28, 27, 26, 25, 24, 23, 22, 21, 20, 19, 18, 17, 16}
- **AND** `range` in offsets 50, 53 and 54 is `ui16_adc_pedal_torque_range`
- **AND** menu ranges and defaults come from `firmware/common/src/configscreen.c` and `firmware/common/include/eeprom.h`; the protocol code itself does not range-check them

#### Scenario: Byte 8 feature flags
- **WHEN** offset 8 is built
- **THEN** b0 = `ui8_startup_motor_power_boost_feature_enabled`
- **AND** b1 = `ui8_startup_boost_at_zero & 1` (only value 1 = speed sets it; 0 = cadence and 2 = auto give 0)
- **AND** b2 = `ui8_smooth_start_enabled`
- **AND** b3 = `ui8_torque_sensor_calibration_feature_enabled`
- **AND** b4 = `ui8_assist_with_error_enabled`
- **AND** b5 = `ui8_motor_assistance_startup_without_pedal_rotation` (the display forces it to 0 when extended boost is enabled, or when the torque offset adjustment is not above `middle_offset - calibration_offset`)
- **AND** b6 = `ui8_motor_type & 1` (menu labels: 0 = "48V", 1 = "36V")
- **AND** b7 = `ui8_eMTB_based_on_power`

#### Scenario: Byte 80 feature flags
- **WHEN** offset 80 is built
- **THEN** b0 = `ui8_pedal_cadence_fast_stop` (the display sets it when `ui8_motor_deceleration_adjustment == 100`)
- **AND** b1 = `ui8_field_weakening_feature_enabled`, b2 = `ui8_coast_brake_enable`, b3 = `ui8_torque_modes_based_on_power`, b4 = `ui8_extended_boost_enabled`
- **AND** b5-b7 = 0 (code comment: "free for future use")

#### Scenario: Bytes 12-13
- **WHEN** offsets 12 and 13 are built
- **THEN** with `ui8_optional_ADC_function` = `NOT_IN_USE` (0) both bytes are 0
- **AND** with `TEMPERATURE_CONTROL` (1) they are `ui8_motor_temperature_min_limit_value` and `ui8_motor_temperature_max_limit_value` in degrees C (defaults 65 and 85), each plus 50 when `ui8_temperature_sensor_type == TMP36` (1); LM35 (0) has no offset
- **AND** with `THROTTLE_CONTROL` (2) they are `ui8_adc_throttle_min_value` and `ui8_adc_throttle_max_value` (defaults 47 and 176)

#### Scenario: Side effects of building the frame
- **WHEN** a CONFIGURATIONS frame is built
- **THEN** the globals `ui8_throttle_legal` and `ui8_cruise_legal` are recomputed (they feed PERIODIC offset 5 b6 and b7)
- **AND** they are not recomputed at any other time

#### Scenario: Worked example for byte-for-byte comparison
- **WHEN** `state.c` is compiled on a host (`-DDISPLAY_860C`, motor version constants 0/21/52) and `rt_send_tx_package(FRAME_TYPE_CONFIGURATIONS)` is called with: low-voltage cut-off 0x1A2B, wheel perimeter 0x3C4D, battery max current 0x71, boost feature 1, `startup_boost_at_zero` 1, torque calibration feature 1, start-without-pedal 1, eMTB-on-power 1 (all other flag inputs 0), startup boost torque factor 300, cadence step 0x33, optional ADC function `THROTTLE_CONTROL` with throttle min/max 47/176, acceleration 0x55, deceleration 0x66, offset adjustment 0x77, range adjustment 0x78, angle index 20, smooth start counter 0x79, overcurrent delay 0x7A, extended boost multiplier/threshold/ramp-down/reference voltage 0x7B/0x7C/0x7D/0x7E, torque ADC offset 0x1F2E, torque ADC range 0x2A3B, cadence-fast-stop 1, coast-brake-enable 1, extended boost enabled 1, coast ADC 0x7F, lights configuration 0x80, step x100 0x81, step adv x100 0x82, ADC threshold 0x83
- **THEN** the 88 bytes are (offsets 16-49, 59, 64-75 and 85 are 0x00):
  - `00: 59 56 03 2B 1A 4D 3C 71 AB 00 96 33 2F B0 55 66`
  - `48: 00 00 77 78 24 06 14 79 52 7A 00 00 7B 7C 7E 7D`
  - `76: 2E 1F 3B 2A 15 7F 80 82 83 00 27 FB`
- **AND** the harness output was cross-checked against the layout table above for every offset (including `EEPROM_VERSION` 0x52 at offset 56 and the AUTO boost bit at offset 58, which is 0 in this example and 1 when `startup_boost_at_zero == 2`)

_Source: `firmware/common/src/state.c` `rt_send_tx_package()` case `FRAME_TYPE_CONFIGURATIONS` (lines 382-526) and the `ui_vars` to `rt_vars` copy inside `copy_rt_to_ui_vars()` (lines 973-1340); `firmware/common/src/configscreen.c` (ranges); `firmware/common/include/eeprom.h` (defaults)._

### Requirement: PERIODIC frame layout (display to motor)
The display SHALL send a 15-byte type-2 frame (`LEN` = 13) every 100 ms while the handshake state is READY, carrying assist, state flags and limits in offsets 3-11, and SHALL not write offset 12.

#### Scenario: Byte layout of TX type 2
- **WHEN** `rt_send_tx_package(FRAME_TYPE_PERIODIC)` runs
- **THEN** the frame is:

| Offset | Content | Source / encoding |
|---|---|---|
| 0 | `0x59` | start |
| 1 | `0x0D` (13) | `LEN` |
| 2 | `0x02` | type |
| 3 | assist factor | if `ui8_assist_level == 0`: 0. Riding modes 1-4: `ui8_assist_level_factor[riding_mode-1][assist_level-1]`. Hybrid (mode 5): `ui8_assist_level_factor[POWER_MODE][assist_level-1]`. If riding mode is 4 (eMTB) and the motor patch version is exactly 43: `factor * 10 / 127` (16-bit arithmetic) |
| 4 | assist level or torque factor | if `ui8_assist_level == 0`: 0. Riding modes 1-4: `ui8_assist_level` (1-9, used by the motor for manual FOC tests). Hybrid: `ui8_assist_level_factor[TORQUE_MODE][assist_level-1]` |
| 5 | state flags | scenario "Byte 5 state flags" |
| 6 | power limit | `ui8_street_mode_power_limit_div25` if street mode is enabled, else `ui8_motor_power_limit_div25`; unit 25 W (value = watts / 25; menu 25-1500 W gives 1-60) |
| 7 | walk assist speed | if `ui8_assist_level == 0`: 0, else `ui8_walk_assist_level_factor[assist_level-1]` (menu "Speed n" 0-60, shown with one decimal, so 0.1 km/h units) |
| 8 | riding mode | `rt_vars.ui8_riding_mode`: 1 power, 2 torque, 3 cadence, 4 eMTB, 5 hybrid |
| 9 | max speed | km/h; scenario "Byte 9 selection" |
| 10 | optional ADC function | 0 `NOT_IN_USE`, 1 `TEMPERATURE_CONTROL`, 2 `THROTTLE_CONTROL`; scenario "Bytes 10-11 gating" |
| 11 | virtual throttle | `ui8_throttle_virtual * 255 / 100` (virtual throttle 0-100 %), subject to the same gating |
| 12 | **not written** | **Quirk:** keeps whatever the shared TX buffer holds, which is byte 12 of the most recently built CONFIGURATIONS frame (0 if none was built yet) |
| 13 | CRC low | |
| 14 | CRC high | |

#### Scenario: Byte 5 state flags
- **WHEN** offset 5 is built
- **THEN** the bits are:

| Bit | Name | Value |
|---|---|---|
| b0 | lights | `rt_vars.ui8_lights & 1` |
| b1 | walk assist | `ui8_walk_assist_state`: set when assist level != 0, walk-assist feature enabled and the walk-assist button state `rt_vars.ui8_walk_assist` is set; cleared while `ui8_cruise_state` is set |
| b2 | assist level present | 1 when `ui8_assist_level != 0` |
| b3 | cruise | `ui8_cruise_state` (scenario "Cruise state") |
| b4 | startup assist | `ui8_startup_assist`, only when assist level != 0 and `ui8_startup_assist_feature_enabled` != 0 |
| b5 | throttle enabled | 1 when (`ui8_throttle_feature_enabled` != 0 and street mode off) or (street mode on and `ui8_street_mode_throttle_enabled` != 0) |
| b6 | throttle legal | global `ui8_throttle_legal`, computed only in the last built CONFIGURATIONS frame |
| b7 | cruise legal | global `ui8_cruise_legal`, computed only in the last built CONFIGURATIONS frame |

#### Scenario: Cruise state
- **WHEN** the walk-assist button state is set and cruise is allowed (`ui8_cruise_feature_enabled` != 0 with street mode off, or `ui8_street_mode_cruise_enabled` != 0 with street mode on)
- **THEN** `ui8_cruise_state` becomes 1 once `ui16_wheel_speed_x10 >= CRUISE_THRESHOLD_SPEED_X10` (90, i.e. 9.0 km/h) and stays 1 while the button state and permission hold
- **AND** when the button state or the permission is gone, `ui8_cruise_state` is reset to 0

#### Scenario: Legal flags computed in CONFIGURATIONS
- **WHEN** a CONFIGURATIONS frame is built
- **THEN** `ui8_throttle_legal` = 1 if (throttle mode `WP_6KM_H_AND_PEDALING` (3) and wheel speed x10 > 60 and street mode off) or (throttle mode `PEDALING` (1) and street mode off) or the same two tests on `ui8_street_mode_throttle_enabled` with street mode on; otherwise 0
- **AND** `ui8_cruise_legal` = 1 if the active cruise mode (street or normal, per street-mode state) equals `PEDALING` (1); otherwise 0
- **AND** **Quirk:** because only the CONFIGURATIONS build updates them, toggling street mode on the main screen does not refresh PERIODIC b6 and b7 until the next configuration exchange

#### Scenario: Byte 9 selection
- **WHEN** offset 9 is built
- **THEN** the value is `SPEED_LIMIT_WITHOUT_PEDALING` (6 km/h) if any row of the table holds, where "throttle input" means `ui8_throttle_adc_map != 0 || ui8_throttle_virtual != 0` and "no cadence" means `ui8_pedal_cadence == 0`:

| # | Condition |
|---|---|
| 1 | street off, `ui8_throttle_feature_enabled == WP_6KM_H_ONLY` (2), throttle input, no cadence |
| 2 | street off, throttle feature `WP_6KM_H_AND_PEDALING` (3), wheel speed x10 > 60, throttle input, no cadence |
| 3 | street on, `ui8_street_mode_throttle_enabled == 2`, throttle input, no cadence |
| 4 | street on, street throttle == 3, wheel speed x10 > 60, throttle input, no cadence |
| 5 | `ui8_walk_assist_state` set and `ui8_cruise_state` clear |
| 6 | street off, throttle feature < `UNCONDITIONAL` (4), `ui8_startup_assist_speed_limit` set, no cadence |
| 7 | street on, street throttle < 4, `ui8_startup_assist_speed_limit` set, no cadence |

- **AND** otherwise the value is `ui8_street_mode_speed_limit` when street mode is on, else `ui8_wheel_max_speed` (km/h, menu 1-99, default 25)

#### Scenario: Bytes 10-11 gating
- **WHEN** any of the following is true: `ui8_throttle_feature_enabled == 0` (regardless of street mode); street off, throttle feature == `WP_6KM_H_ONLY` and wheel speed x10 > 70 (`MAX_SPEED_WITHOUT_PEDALING_x10`); street on and `ui8_street_mode_throttle_enabled == 0`; street on, street throttle == `WP_6KM_H_ONLY` and wheel speed x10 > 70; or `ui8_assist_level == 0`
- **THEN** offset 11 is 0 for every optional ADC function
- **AND** offset 10 is forced to 0 (`NOT_IN_USE`) only when `ui8_optional_ADC_function == THROTTLE_CONTROL`
- **AND** when none of these conditions holds, offset 11 is `ui8_throttle_virtual * 255 / 100` and offset 10 is `ui8_optional_ADC_function` unchanged

#### Scenario: Worked examples for byte-for-byte comparison
- **WHEN** `state.c` is compiled on a host (`-DDISPLAY_860C`) and `rt_send_tx_package(FRAME_TYPE_PERIODIC)` is called with: assist level 3, riding mode 5 (hybrid), `assist_level_factor[POWER_MODE][2]` 0xA1, `[TORQUE_MODE][2]` 0xA2, `walk_assist_level_factor[2]` 0x35, motor power limit 20 (x25 W), street power limit 10, wheel max speed 25, street speed limit 15, street mode off, lights 1, throttle feature 4 (`UNCONDITIONAL`), virtual throttle 50, optional ADC function `THROTTLE_CONTROL`, no CONFIGURATIONS frame built yet
- **THEN** the 15 bytes are `59 0D 02 A1 A2 25 14 35 05 19 02 7F 00 57 16`
- **AND** after a CONFIGURATIONS frame whose offset 12 was 0x2F, the same PERIODIC inputs give `59 0D 02 A1 A2 25 14 35 05 19 02 7F 2F 16 CA` (offset 12 is the stale 0x2F, and the CRC changes accordingly)
- **AND** with assist level 1, riding mode 1, `assist_level_factor[POWER_MODE][0]` 50, throttle feature `PEDALING` (1), cruise feature `PEDALING` (1), street mode off and a prior CONFIGURATIONS frame built with those features, offset 5 is `0xE4` (b2 assist present, b5 throttle enabled, b6 and b7 legal)
- **AND** with riding mode 4, motor patch 43 and `assist_level_factor[eMTB_MODE][0]` 127, offset 3 is `0x0A`
- **AND** with assist level 0, offsets 3, 4 and 7 are 0x00

_Source: `firmware/common/src/state.c` `rt_send_tx_package()` case `FRAME_TYPE_PERIODIC` (lines 207-380); `firmware/common/include/state.h` (`#define`s, lines 24-56); `firmware/common/include/mainscreen.h` (`CRUISE_THRESHOLD_SPEED_X10`); `firmware/common/include/eeprom.h` (`POWER_MODE` to `eMTB_MODE`)._

### Requirement: PERIODIC frame layout (motor to display)
The display SHALL decode the motor type-2 frame using the offsets and scalings below, but only while the handshake state is READY.

#### Scenario: Byte layout of RX type 2
- **WHEN** a valid type-2 frame is taken from the RX buffer in state `MOTOR_INIT_READY`
- **THEN** the fields are decoded as follows (display variable in `rt_vars` unless noted):

| Offset | Bits | Display variable | Scaling / meaning |
|---|---|---|---|
| 0 | all | start byte | `0x43` |
| 1 | all | `LEN` | expected 27 (frame length 29) **[UNVERIFIED: motor side]** |
| 2 | all | type | `0x02` |
| 3 | b7-b0 | `ui16_adc_battery_voltage` bits 7-0 | 10-bit ADC value |
| 4 | b5-b4 | `ui16_adc_battery_voltage` bits 9-8 | `(byte & 0x30) << 4`; b7-b6 and b3-b0 are not read |
| 5 | all | `ui8_battery_current_x5` | battery current in 0.2 A units (raw = amps x 5) |
| 6 | b7-b0 | `ui16_wheel_speed_x10` bits 7-0 | wheel speed in 0.1 km/h units |
| 7 | b1-b0 | `ui16_wheel_speed_x10` bits 9-8 | speed = `(byte6 \| byte7 << 8) & 0x3FF`; the display clamps it to 999 (99.9 km/h) |
| 7 | b7-b6 | `ui16_adc_pedal_torque_sensor` bits 9-8 | `(byte & 0xC0) << 2`; b5-b2 are not read |
| 8 | b0 | `ui8_braking` | 1 = brake active |
| 8 | b3-b1 | `ui8_motor_hall_sensors` | `(byte >> 1) & 7` |
| 8 | b4 | `ui8_speed_limit_high_flag` | 1 = speed limit warning |
| 8 | b5 | `ui8_voltage_cut_off_flag` | 1 = battery voltage cut-off warning |
| 8 | b6 | `ui8_voltage_shutdown_flag` | 1 = undervoltage shutdown (selects "undervoltage" instead of "fatal" for error bit b5 of offset 19) |
| 8 | b7 | `ui8_pwm_frequency_flag` | 1 sets `ui_vars.ui8_pwm_frequency` = 19 (kHz), 0 sets 18 |
| 9 | all | `ui8_adc_throttle` | raw throttle ADC byte |
| 10 | all | depends on the display optional ADC function | scenario "Byte 10 meaning" |
| 11 | all | `ui16_adc_pedal_torque_sensor` bits 7-0 | combined with offset 7 b7-b6 into a 10-bit value |
| 12-13 | all | `ui16_adc_pedal_torque_delta` | u16 LE raw ADC delta; used for pedal power |
| 14 | all | `ui8_pedal_cadence` | rpm (menu label "rpm") |
| 15 | all | `ui8_duty_cycle` | raw byte shown unscaled by the display **[UNVERIFIED: scale defined by the motor]** |
| 16-17 | all | `ui16_motor_speed_erps` | u16 LE, motor electrical revolutions per second (name used by the display) |
| 18 | all | `ui8_foc_angle` (and `ui8_field_weakening_angle`) | scenario "Patch 52 or newer" / "Patch older than 52" |
| 19 | all | `ui8_error_states` | error bit field, scenario "Error bits" |
| 20 | all | `ui8_motor_current_x5` | motor current in 0.2 A units |
| 21-23 | all | `ui_vars.ui32_wheel_speed_sensor_tick_counter` | 24-bit LE counter of wheel sensor ticks; the display converts to distance with `ui16_wheel_perimeter` (mm) |
| 24-25 | all | `ui16_adc_pedal_torque_delta_boost` | u16 LE raw |
| 26 | all | see scenarios "Patch 52 or newer" / "Patch older than 52" | |
| 27-28 | all | not read by the display | |

#### Scenario: Byte 10 meaning
- **WHEN** offset 10 is decoded
- **THEN** its meaning follows the display setting `ui_vars.ui8_optional_ADC_function`, not anything the motor reports
- **AND** `NOT_IN_USE` (0) sets temperature 0 and throttle map 0
- **AND** `TEMPERATURE_CONTROL` (1) sets `ui8_motor_temperature` = byte, minus 50 for `TMP36` (result 0 when the byte is 50 or less); for LM35 the byte is degrees C
- **AND** `THROTTLE_CONTROL` (2) sets `ui8_throttle_adc_map` = byte

#### Scenario: Error bits
- **WHEN** offset 19 (or offset 3 of the FIRMWARE_VERSION frame) is stored in `ui8_error_states`
- **THEN** the display maps the lowest set bit to an error index: b0 `ERROR_NOT_INIT` (1), b1 `ERROR_TORQUE_SENSOR` (2), b2 `ERROR_CADENCE_SENSOR` (3), b3 `ERROR_MOTOR_BLOCKED` (4), b4 `ERROR_THROTTLE` (5), b5 `ERROR_UNDERVOLTAGE` (9) when `ui8_voltage_shutdown_flag` is set else `ERROR_FATAL` (6), b6 `ERROR_BATTERY_OVERCURRENT` (7), b7 `ERROR_SPEED_SENSOR` (8)
- **AND** the on-screen strings and priorities belong to the `screens-navigation` capability

#### Scenario: Battery voltage and current scaling in the display
- **WHEN** the display converts the received values each tick
- **THEN** voltage in 0.1 V units = `(IIR_filtered(adc * 866) / 1000) * ui16_battery_voltage_calibrate_percent_x10 / 1000`, with `ADC_BATTERY_VOLTAGE_PER_ADC_STEP_X10000` = 866 (about 0.0866 V per ADC step), an IIR filter coefficient of 3 (`BATTERY_VOLTAGE_FILTER_COEFFICIENT`) and calibration percent default 1000
- **AND** battery current and motor current use an IIR coefficient of 2 (`BATTERY_CURRENT_FILTER_COEFFICIENT`, `MOTOR_CURRENT_FILTER_COEFFICIENT`) on the 0.2 A raw values

_Source: `firmware/common/src/state.c` `communications()` case `FRAME_TYPE_PERIODIC` (lines 1425-1535), `rt_low_pass_filter_battery_voltage_current_power()` (lines 556-600); `firmware/common/src/mainscreen.c` `warnings()` (lines 1341-1363); `firmware/common/include/mainscreen.h`; `firmware/common/include/state.h` (`ADC_BATTERY_VOLTAGE_PER_ADC_STEP_X10000`, filter coefficients)._

### Requirement: Firmware-version dependent decoding
The display SHALL decode RX PERIODIC offsets 18 and 26 and one derived current value according to the motor patch version received in the FIRMWARE_VERSION frame.

#### Scenario: Patch 52 or newer
- **WHEN** `g_tsdz2_firmware_version.patch >= 52`
- **THEN** offset 18 b3-b0 is `ui8_foc_angle` and b5-b4 is `ui8_field_weakening_angle` (b7-b6 ignored)
- **AND** offset 26 is `ui8_adc_pedal_torque_increment` (used for the automatic startup-assist threshold)
- **AND** `ui16_adc_battery_current = (ui16_battery_current_filtered_x5 * 20) / BATTERY_CURRENT_PER_10_BIT_ADC_STEP_X100` (16) is derived locally

#### Scenario: Patch older than 52 (accepted range 43-51)
- **WHEN** `g_tsdz2_firmware_version.patch < 52`
- **THEN** offset 18 is the whole `ui8_foc_angle` and `ui8_field_weakening_angle` is left unchanged
- **AND** offset 26 is `ui16_adc_battery_current` (raw byte) and `ui8_adc_pedal_torque_increment` is 0

#### Scenario: Patch 43
- **WHEN** the motor patch version is exactly 43 and the riding mode is eMTB
- **THEN** TX PERIODIC offset 3 is scaled by 10/127 (compatibility with v20.1C-4.3)

#### Scenario: Version before the first FIRMWARE_VERSION frame
- **WHEN** no version frame has been received yet
- **THEN** `g_tsdz2_firmware_version` is `{ major = 0xFF, minor = 0, patch = 0 }`, so the "older than 52" decoding applies

_Source: `firmware/common/src/state.c` line 69 (initial version), `communications()` lines 1479-1535, `rt_low_pass_filter_battery_voltage_current_power()` (line 579-581), `rt_send_tx_package()` lines 216-221._

### Requirement: FIRMWARE_VERSION response decoding
The display SHALL read the motor version from offsets 4-6 of the type-4 frame and SHALL also store offset 3 as the error state byte.

#### Scenario: Layout of RX type 4
- **WHEN** a type-4 frame is accepted in state `MOTOR_INIT_WAIT_MOTOR_FIRMWARE_VERSION`
- **THEN** offset 3 is `rt_vars.ui8_error_states`, offset 4 is `g_tsdz2_firmware_version.major`, offset 5 is `.minor` and offset 6 is `.patch`
- **AND** the state becomes `MOTOR_INIT_GOT_MOTOR_FIRMWARE_VERSION`
- **AND** `LEN` is not checked (the minimum meaningful `LEN` is 7)

#### Scenario: Version frame outside the handshake
- **WHEN** a type-4 frame is received while the state is `MOTOR_INIT_READY`
- **THEN** it is decoded (READY accepts every type) and the state is forced to `MOTOR_INIT_GOT_MOTOR_FIRMWARE_VERSION`, which restarts the configuration handshake (**Quirk**)

_Source: `firmware/common/src/state.c` `communications()` lines 1385-1410 (gating) and 1537-1543 (decoding)._

### Requirement: STATUS response decoding
The display SHALL read the motor initialization status from offset 3 of the type-1 frame and SHALL act on it only while waiting for the configuration acknowledgement.

#### Scenario: Status values
- **WHEN** a type-1 frame is accepted in `MOTOR_INIT_WAIT_CONFIGURATIONS_OK`, `MOTOR_INIT_WAIT_GOT_CONFIGURATIONS_OK` or READY
- **THEN** `ui8_g_motor_init_status = rx[3]` with `MOTOR_INIT_STATUS_RESET` = 0 (motor has not accepted a configuration), `MOTOR_INIT_STATUS_GOT_CONFIG` = 1 (configuration received, motor initializing) and `MOTOR_INIT_STATUS_INIT_OK` = 2 (motor ready)
- **AND** any other value is stored but matches none of the three branches, so the handshake keeps polling

_Source: `firmware/common/src/state.c` `communications()`, `motor_init()`; `firmware/common/include/state.h` `motor_init_status_t` (names of the numeric values as given in the enum; the meaning text is an interpretation of those names)._

### Requirement: Handshake state machine
The display SHALL run a boot-time handshake with ALIVE wait, VERSION request, configuration send and status poll before it starts periodic traffic.

#### Scenario: Sequence
- **WHEN** the display boots (`g_motor_init_state = MOTOR_INIT_GET_MOTOR_ALIVE`)
- **THEN** the order is: (1) wait for RX type 0; (2) send TX type 4 every tick until RX type 4 arrives; (3) check the version; (4) send TX type 3, then poll with TX type 1 until RX type 1 reports `INIT_OK`; (5) `MOTOR_INIT_READY`: send TX type 2 every tick
- **AND** on a tick where the state changes, the fall-through code in `motor_init()` performs the first action of the next state immediately (ALIVE received: the version request is sent in the same tick; version accepted: CONFIGURATIONS is sent in the same tick)

#### Scenario: Timeouts
- **WHEN** a phase does not finish
- **THEN** each phase arms `ui16_motor_init_command_error_cnt = 500` ticks (about 50 s at 100 ms)
- **AND** the ALIVE timeout shows `"Error brakes or comms"` (short `"e: brakes"`) and restarts the ALIVE wait indefinitely
- **AND** the VERSION timeout shows `"Error RX line"` (`"e: RX"`) and enters the terminal state `MOTOR_INIT_ERROR_GET_FIRMWARE_VERSION`
- **AND** the CONFIGURATIONS timeout shows `"Error set config"` (`"e: config"`) and enters the terminal state `MOTOR_INIT_ERROR_SET_CONFIGURATIONS`
- **AND** the terminal error states are excluded from `motor_init()`, so no further traffic is generated until power cycle

#### Scenario: Configuration exchange sub-machine
- **WHEN** the state is `MOTOR_INIT_WAIT_CONFIGURATIONS_OK` or `MOTOR_INIT_WAIT_GOT_CONFIGURATIONS_OK`
- **THEN** sub-state `SEND_CONFIG` sends TX type 3 and sets a retry counter of 5; `GET_STATUS` sends TX type 1; `CHECK_STATUS` on the following tick evaluates `ui8_g_motor_init_status`
- **AND** status 0 decrements the counter and polls again (after 5 unsuccessful checks, about 1 s, TX type 3 is re-sent)
- **AND** status 1 moves to `MOTOR_INIT_WAIT_GOT_CONFIGURATIONS_OK` and keeps polling every second tick
- **AND** status 2 moves to `MOTOR_INIT_READY` and resets `ui8_g_motor_init_status` to 0

_Source: `firmware/common/src/state.c` `motor_init()` (lines 1596-1719); `firmware/common/include/state.h` `motor_init_state_t`, `motor_init_state_config_t`. The enum values `MOTOR_INIT_RECEIVED_MOTOR_FIRMWARE_VERSION` and `MOTOR_INIT_ERROR` are never assigned._

### Requirement: Motor firmware version compatibility check
The display SHALL continue the handshake only when the motor reports major 0, minor 21 and patch at least 43, and SHALL otherwise stop in a terminal error state.

#### Scenario: Accepted and rejected versions
- **WHEN** state `MOTOR_INIT_GOT_MOTOR_FIRMWARE_VERSION` is evaluated
- **THEN** the condition is `major == atoi(TSDZ2_FIRMWARE_MAJOR)` and `minor == atoi(TSDZ2_FIRMWARE_MINOR)` and `patch >= 43` and `atoi(TSDZ2_FIRMWARE_PATCH) >= 43`, with the build constants 0, 21 and 52 from `firmware/common/Makefile.common`
- **AND** on failure the boot status text is `"TSDZ2 firmware error"` (short `"e: firmwa"`) and the state becomes the terminal `MOTOR_INIT_ERROR_FIRMWARE_VERSION`
- **AND** the exact-patch comparison is commented out, so any motor patch from 43 up is accepted

_Source: `firmware/common/src/state.c` `motor_init()` case `MOTOR_INIT_GOT_MOTOR_FIRMWARE_VERSION`; `firmware/common/Makefile.common` (`TSDZ2_FIRMWARE_MAJOR`, `_MINOR`, `_PATCH`)._

### Requirement: Steady-state exchange
The display SHALL send one PERIODIC frame per 100 ms tick in READY state, independent of whether a motor frame was received, and SHALL apply motor PERIODIC frames as they arrive.

#### Scenario: Cadence
- **WHEN** `g_motor_init_state == MOTOR_INIT_READY`
- **THEN** `communications()` ends with `rt_send_tx_package(FRAME_TYPE_PERIODIC)` every tick (10 Hz)
- **AND** the decoded `rt_vars` are copied to `ui_vars` by `copy_rt_to_ui_vars()` from the main loop (`screen_clock()`) at most every 100 ms

#### Scenario: No link supervision after READY
- **WHEN** the motor stops answering after READY
- **THEN** **Quirk:** the display keeps sending PERIODIC frames and keeps showing the last received values
- **AND** no communication-loss timeout exists in `state.c` after READY (the 50 s timeouts apply only during the handshake)

_Source: `firmware/common/src/state.c` `communications()` (line 1557), `rt_processing()`; `firmware/common/src/mainscreen.c` `screen_clock()` (lines 866-890)._

### Requirement: Re-sending configuration after menu exit
The display SHALL restart the configuration exchange when the user leaves the configuration screen while in READY state.

#### Scenario: Leaving the menu
- **WHEN** `configExit()` runs and `g_motor_init_state == MOTOR_INIT_READY`
- **THEN** the state is set to `MOTOR_INIT_SET_CONFIGURATIONS`
- **AND** PERIODIC traffic stops while the configuration exchange (TX type 3, TX type 1 polls, wait for status 2) runs again, then PERIODIC resumes
- **AND** this is the only code path other than the boot handshake that sends a CONFIGURATIONS frame

_Source: `firmware/common/src/configscreen.c` `configExit()` (lines 650-662)._

### Requirement: Motor simulation mode
The display SHALL disable its motor-simulation path in all 860C builds and SHALL enter it in 850C, 850C_2021 and SW102 builds when the display ADC measures below 14.0 V at start-up.

#### Scenario: 860C build
- **WHEN** `motor_init()` runs for the first time on `DISPLAY_860C`, `DISPLAY_860C_V12` or `DISPLAY_860C_V13`
- **THEN** `sim = 0` and the boot text is `"Wait TSDZ2"`

#### Scenario: 850C build
- **WHEN** `battery_voltage_10x_get() < MIN_VOLTAGE_10X` (140) on `DISPLAY_850C`, `DISPLAY_850C_2021` or `SW102`
- **THEN** the state is `MOTOR_INIT_SIMULATING`, no frame is sent, and no RX is parsed (the data generator `parse_simmotor()` is commented out)

_Source: `firmware/common/src/state.c` `motor_init()` (lines 1610-1629), `communications()` (lines 1385-1389)._

## Known gaps and uncertainties
- **Motor side not verified from this repository.** This repository contains no motor firmware. Motor-side facts come from the motor-side baseline and are marked **[MOTOR-SIDE CLAIM]** in the section "Cross-check with the motor-side baseline". Per that baseline the motor sends ALIVE every 50 ms until it receives its first valid frame, replies with `LEN` 3 (ALIVE), 4 (STATUS), 27 (PERIODIC), 3 (CONFIGURATIONS) and 7 (FIRMWARE_VERSION), and always writes 29 bytes. Still unknown from display code: whether the motor answers each PERIODIC with exactly one type-2 frame; the scale of RX offset 15 (duty) and the exact meaning of RX offsets 16-17 beyond the names used here; RX offset 4 bits 7-6 and 3-0, RX offset 7 bits 5-2 and RX offsets 27-28 (not read by the display).
- **PERIODIC offset 12** is not written by the display. It holds the stale byte 12 of the last CONFIGURATIONS frame. The motor reads PERIODIC only up to offset 11 and ignores it **[MOTOR-SIDE CLAIM]**.
- **CONFIGURATIONS unused offsets** (16-49, 59, 64-75, 85) are always 0x00; the motor does not read offsets 9, 16-49, 59 and 64-75 **[MOTOR-SIDE CLAIM]** (offset 85 is padding; the motor needs `LEN` of at least 85).
- **Derived-bit staleness:** PERIODIC offset 5 b6 (`throttle_legal`) and b7 (`cruise_legal`) are refreshed only when a CONFIGURATIONS frame is built.
- **Wheel tick counter wrap:** the display subtracts a 32-bit offset from a 24-bit counter (`rt_calc_odometer()`); behavior at the 24-bit wrap of the motor counter is not verified.
- **Start-up DMA burst** of 88 zero bytes is inferred from the DMA/USART init order, not observed on hardware.
- **Status value semantics** (0/1/2 = reset / got config / init ok) come from the enum names only.
- **SW102** uses a different UART driver (`firmware/SW102/src/sw102/uart.c`, `app_uart_fifo_mod.c`) that was not reviewed; the frame definitions in `state.c` are shared.
- **Verification method.** TX layouts (CONFIGURATIONS and PERIODIC, including the stale offset 12, the bit fields and the conditional branches in the worked examples) were checked by compiling the real `firmware/common/src/state.c` on a host with a small harness (`rt_send_tx_package()` called with marker values, UART stubbed). RX decoding, the handshake and the ISR parser were verified by reading the code only; they were not executed.
- **Forum cross-check** (Endless Sphere thread by mbrusa) was not used for this capability; everything above is from source.

### Cross-check with the motor-side baseline
Compared with the motor-side OpenSpec baseline (repository `j0bro/TSDZ2-Smart-EBike-860C`, branch `j0bro-openspec-baseline-motor-protocol`, commit `23a7494`, motor master `5244193`). Motor-side statements are **[MOTOR-SIDE CLAIM]**: they were confirmed by the motor-side session from the motor code (file and line references are as reported by that session), not from code in this repository. Display-side statements come from the display code cited in this spec.

- **Match:** start bytes, `LEN` rule, CRC-16/MODBUS low byte first, frame types 0-4, TX `LEN` 13 (PERIODIC, needs at least 12) and 86 (CONFIGURATIONS, at most 86, needs at least 85), request frames `LEN` 3, RX `LEN` 3/4/27/7 for ALIVE/STATUS/PERIODIC/FIRMWARE_VERSION, FIRMWARE_VERSION payload offsets 3-6, STATUS payload offset 3 (0/1/2), all PERIODIC TX offsets 3-11, all CONFIGURATIONS offsets read by the motor, all PERIODIC RX offsets 3-26, and the motor version 0.21.52 that equals the display build constants.
- **Differs in detail (confirmed harmless on the motor side [MOTOR-SIDE CLAIM]):**
  - PERIODIC TX offset 4 is the assist level (1..n) in riding modes 1-4 and the hybrid torque factor only in riding mode 5; the motor summary names only the hybrid use. The motor uses PERIODIC offset 4 only in `apply_hybrid_assist()`.
  - PERIODIC TX offset 12 is stale (see "Known gaps"). The motor reads PERIODIC only up to offset 11, so the stale byte is ignored.
  - CONFIGURATIONS offset 80 bit 0 (cadence fast stop, set when the deceleration adjustment is 100) is marked `// not used` in the motor code (`ebike_app.c:2437`). Bit 3 is named `ui8_torque_modes_based_on_power` in the display and "constant power" in the motor summary.
  - PERIODIC RX offset 7: the display reads bits 1-0 (speed bits 9-8, mask 0x3FF); the motor summary says bits 2-0. Bit 2 is ignored by the display.
  - Battery voltage: the display uses 866/10000 V per ADC step (0.0866); the motor summary says 0.087.
  - The display sends riding mode 1-5 only; the motor summary allows 0..8.
  - The motor summary says offset 9 = 0 switches the speed limit off. The display menus limit the max speed and the street speed limit to 1-99 km/h (`configscreen.c` lines 32, 326), so the display does not send 0 in normal use.
- **Confirmed interoperability fact 1: stale bytes after short motor replies.** The motor sends `UART_NUMBER_DATA_BYTES_TO_SEND` = 29 bytes for every reply (motor `ebike_app.c:213`, TX interrupt `ebike_app.c:1994`), so the bytes after the CRC of an ALIVE, STATUS, CONFIGURATIONS or FIRMWARE_VERSION reply are stale buffer content [MOTOR-SIDE CLAIM].
  - At cold boot these bytes are fixed (the FIRMWARE_VERSION CRC bytes `0x15 0x34`, then zeros) and contain no `0x43`. The motor session checked all 256 system-state values for the FIRMWARE_VERSION CRC [MOTOR-SIDE CLAIM].
  - After a menu exit the handshake runs again while motor TX bytes 9-28 still hold the last PERIODIC frame: wheel ticks (u24), its CRC, the torque ADC low byte, and the temperature when TMP36 is used. These bytes can contain `0x43` [MOTOR-SIDE CLAIM].
  - The display ISR (`usart1.c` `USART1_IRQHandler()`) ends a frame after `LEN + 2` bytes and returns to state 0. A stale `0x43` restarts it, and the next byte becomes `LEN` without a range check. The false frame then consumes the following bytes, including the next real reply, until its CRC fails. The receive array is `ui8_rx[29]`, so a false `LEN` above 27 writes past the end of the array (`ui8_rx[cnt + 2]`).
  - The same missing bound check applies to line noise.
  - PERIODIC replies (`LEN` 27, 29 bytes) leave no trailing bytes, so the hazard exists only during the handshake, including the handshake that restarts after a menu exit.
- **Confirmed interoperability fact 2: CONFIGURATIONS offsets 12-13 at power-on.** The motor reads offsets 12-13 only inside `switch (ui8_optional_ADC_function)` (motor `ebike_app.c:2317`). That variable is set only from PERIODIC offset 10 and is 0 at cold boot [MOTOR-SIDE CLAIM].
  - The display sends CONFIGURATIONS before any PERIODIC frame in the boot handshake (`motor_init()`, `communications()`), and builds offsets 12-13 from its own optional ADC setting.
  - Therefore after every power-on the motor uses its defaults (motor temperature limits 65 and 85 degC, or throttle ADC 47 and 176) until a CONFIGURATIONS frame arrives after a menu exit [MOTOR-SIDE CLAIM]. The display defaults are the same numbers (65/85 and 47/176), so the effect is visible only when the user changed these menu values.
  - The display sends PERIODIC offset 10 = 0 when the optional ADC function is `THROTTLE_CONTROL` and the throttle is gated off or the assist level is 0 (scenario "Bytes 10-11 gating"). For throttle, the CONFIGURATIONS frame must therefore also arrive while PERIODIC offset 10 is not gated to 0. With `TEMPERATURE_CONTROL` the display always sends offset 10 = 1.
- **Error mapping:** the display prints `e: N <text>` where N is its own index (bit number + 1 for bits 0-4, 6, 7; bit 5 gives 6 "Fatal Error"). Index 9 "Undervoltage" appears only when error bit 5 and PERIODIC RX offset 8 bit 6 are both set.
- **Still open:** the scale of RX offset 15 (duty). The display shows the raw byte.
