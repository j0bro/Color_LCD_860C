/*
 * 860C display UI simulator - simulated TSDZ2 motor controller.
 *
 * Follows the motor-side protocol baseline of j0bro/TSDZ2-Smart-EBike-860C
 * (openspec/specs/display-protocol/ in that repository): 50 ms communication slots, ALIVE until
 * the first valid display frame, one reply per received frame, init status
 * 0/1/2 with a 1.0 s delay after CONFIGURATIONS, latched system-state bits and
 * communication loss after 31 empty slots. Telemetry comes from the simulator
 * inputs; duty cycle, ERPS, FOC angle and hall states are synthetic.
 *
 * Released under the GPL License, Version 3
 */
#include <string.h>

#include "sim_internal.h"

#define SLOT_MS 50
#define SLOT_PHASE_MS 17  /* slots are not aligned with the display 100 ms tick */
#define REPLY_TX_MS 16    /* 29 bytes at 19200 baud 8N1 = 15.1 ms */
#define INIT_DELAY_MS 1000
#define COMM_LOSS_SLOTS 30

#define FRAME_ALIVE 0
#define FRAME_STATUS 1
#define FRAME_PERIODIC 2
#define FRAME_CONFIGURATIONS 3
#define FRAME_FIRMWARE_VERSION 4

sim_motor_inputs_t sim_motor_in;

static struct {
  int first_contact;
  uint8_t rx[88];
  int rx_pending;
  uint8_t tx[29];
  int tx_len;
  int tx_pending;
  uint32_t tx_deliver_at;
  int init_status;
  int init_delay_running;
  uint32_t config_time;
  int not_init;          /* system-state bit 0 */
  int comm_loss;         /* latched system-state bit 5 */
  int empty_slots;
  /* from display frames */
  int wheel_perimeter_mm;
  int cutoff_x10;
  int torque_adc_offset;
  int assist_on;
  int max_speed_kmh;
  int optional_adc_function;
  uint8_t last_offset10;
  /* telemetry state */
  double wheel_ticks;
  int hall_index;
} m;

void sim_motor_defaults(void) {
  memset(&sim_motor_in, 0, sizeof sim_motor_in);
  sim_motor_in.voltage_x10 = 520;
  sim_motor_in.motor_current_x10 = -1;
  sim_motor_in.temperature_c = 25;
  sim_motor_in.link = 1;
  sim_motor_in.version[0] = 0;
  sim_motor_in.version[1] = 21;
  sim_motor_in.version[2] = 52;
}

void sim_motor_power_on(void) {
  memset(&m, 0, sizeof m);
  m.not_init = 1;
  m.wheel_perimeter_mm = 2100;
  m.cutoff_x10 = 420;
  m.torque_adc_offset = 150;
  m.max_speed_kmh = 25;
  sim_motor_in.error_bits = 0;
  sim_motor_in.undervoltage = 0;
}

int sim_motor_system_state(void) {
  int s = sim_motor_in.error_bits & 0xFE;
  if (m.not_init)
    s |= 0x01;
  if (m.comm_loss || sim_motor_in.undervoltage)
    s |= 0x20;
  return s;
}

static int clamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void send(const uint8_t *payload, int type, int payload_len) {
  uint8_t *f = m.tx;
  int l = 3 + payload_len;
  f[0] = 0x43;
  f[1] = (uint8_t) l;
  f[2] = (uint8_t) type;
  if (payload_len)
    memcpy(f + 3, payload, payload_len);
  uint16_t crc = sim_crc16_modbus(f, l);
  f[l] = (uint8_t) crc;
  f[l + 1] = (uint8_t) (crc >> 8);
  m.tx_len = l + 2;
  m.tx_pending = 1;
  m.tx_deliver_at = sim_ms + REPLY_TX_MS;
}

static int motor_running(void) {
  int state = sim_motor_system_state();
  return m.assist_on && sim_motor_in.cadence_rpm > 0 && sim_motor_in.current_x10 > 0 && !sim_motor_in.brake &&
         !(state & 0x78) && !m.not_init;
}

static void send_periodic(void) {
  static const uint8_t hall_sequence[6] = {1, 3, 2, 6, 4, 5};
  uint8_t p[24];
  int running = motor_running();
  int adc_v = clamp((sim_motor_in.voltage_x10 * 1000 + 433) / 866, 0, 1023);
  int speed = clamp(sim_motor_in.speed_x10, 0, 2047);
  int torque_delta = clamp(sim_motor_in.torque_delta, 0, 1023);
  int torque_adc = clamp(m.torque_adc_offset + torque_delta, 0, 1023);
  int erps = running ? clamp(sim_motor_in.cadence_rpm * 2787 / 1000, 0, 656) : 0;
  int duty = running ? clamp(erps * 100 / 656 + 5, 0, 100) : 0;
  int motor_current_x10 = sim_motor_in.motor_current_x10 >= 0 ? sim_motor_in.motor_current_x10 : sim_motor_in.current_x10;
  uint32_t ticks = (uint32_t) m.wheel_ticks & 0xFFFFFF;

  if (running)
    m.hall_index = (m.hall_index + 1) % 6;

  int flags = 0x80; /* b7: PWM 19 kHz build constant */
  if (sim_motor_in.brake)
    flags |= 0x01;
  flags |= hall_sequence[m.hall_index] << 1;
  if (m.assist_on && m.max_speed_kmh > 0 && speed > (m.max_speed_kmh + 2) * 10)
    flags |= 0x10;
  if (sim_motor_in.voltage_x10 < m.cutoff_x10)
    flags |= 0x20;
  if (sim_motor_in.undervoltage)
    flags |= 0x40;

  uint8_t offset10 = m.last_offset10;
  switch (m.optional_adc_function) {
    case 0: offset10 = 0; break;
    case 1: offset10 = (uint8_t) clamp(sim_motor_in.temperature_c, 0, 255); break;
    case 2: offset10 = (uint8_t) clamp(sim_motor_in.throttle, 0, 255); break;
    default: break; /* function 3: offset 10 keeps the previous value */
  }
  m.last_offset10 = offset10;

  p[0] = (uint8_t) adc_v;                                   /* offset 3 */
  p[1] = (uint8_t) (((adc_v >> 8) & 3) << 4);               /* offset 4 */
  p[2] = (uint8_t) clamp((sim_motor_in.current_x10 + 1) / 2, 0, 255); /* 5: A x5 */
  p[3] = (uint8_t) speed;                                   /* 6 */
  p[4] = (uint8_t) (((speed >> 8) & 7) | (((torque_adc >> 8) & 3) << 6)); /* 7 */
  p[5] = (uint8_t) flags;                                   /* 8 */
  p[6] = (uint8_t) clamp(sim_motor_in.throttle, 0, 255);    /* 9 */
  p[7] = offset10;                                          /* 10 */
  p[8] = (uint8_t) torque_adc;                              /* 11 */
  p[9] = (uint8_t) torque_delta;                            /* 12 */
  p[10] = (uint8_t) (torque_delta >> 8);                    /* 13 */
  p[11] = (uint8_t) clamp(sim_motor_in.cadence_rpm, 0, 255); /* 14 */
  p[12] = (uint8_t) duty;                                   /* 15 */
  p[13] = (uint8_t) erps;                                   /* 16 */
  p[14] = (uint8_t) (erps >> 8);                            /* 17 */
  p[15] = (uint8_t) (running ? clamp(2 + motor_current_x10 / 20, 0, 15) : 0); /* 18: FOC angle, FW 0 */
  p[16] = (uint8_t) sim_motor_system_state();               /* 19 */
  p[17] = (uint8_t) clamp((motor_current_x10 + 1) / 2, 0, 255); /* 20 */
  p[18] = (uint8_t) ticks;                                  /* 21 */
  p[19] = (uint8_t) (ticks >> 8);                           /* 22 */
  p[20] = (uint8_t) (ticks >> 16);                          /* 23 */
  p[21] = (uint8_t) torque_delta;                           /* 24 */
  p[22] = (uint8_t) (torque_delta >> 8);                    /* 25 */
  p[23] = 0;                                                /* 26: torque increment */
  send(p, FRAME_PERIODIC, 24);
}

static void process_frame(const uint8_t *f) {
  uint8_t p[4];
  int type = f[2];
  switch (type) {
    case FRAME_ALIVE:
      send(NULL, FRAME_ALIVE, 0);
      break;
    case FRAME_STATUS:
      p[0] = (uint8_t) m.init_status;
      send(p, FRAME_STATUS, 1);
      break;
    case FRAME_PERIODIC:
      m.init_status = 0;
      m.assist_on = (f[5] >> 2) & 1;
      m.max_speed_kmh = f[9];
      m.optional_adc_function = f[10] & 3;
      send_periodic();
      break;
    case FRAME_CONFIGURATIONS:
      m.cutoff_x10 = f[3] | (f[4] << 8);
      m.wheel_perimeter_mm = f[5] | (f[6] << 8);
      if (f[1] >= 80)
        m.torque_adc_offset = f[76] | (f[77] << 8);
      m.not_init = 1;
      m.init_status = 1;
      m.init_delay_running = 1;
      m.config_time = sim_ms;
      send(NULL, FRAME_CONFIGURATIONS, 0);
      break;
    case FRAME_FIRMWARE_VERSION:
      p[0] = (uint8_t) sim_motor_system_state();
      p[1] = (uint8_t) sim_motor_in.version[0];
      p[2] = (uint8_t) sim_motor_in.version[1];
      p[3] = (uint8_t) sim_motor_in.version[2];
      send(p, FRAME_FIRMWARE_VERSION, 4);
      break;
    default:
      send(NULL, type, 0);
      break;
  }
}

void sim_motor_receive(const uint8_t *frame, int len) {
  if (!sim_motor_in.link)
    return;
  if (len < 5 || frame[0] != 0x59 || frame[1] > 86 || frame[1] + 2 > len) {
    sim_trace_frame("display->motor", frame, len, "motor: invalid frame");
    return;
  }
  int l = frame[1];
  uint16_t crc = sim_crc16_modbus(frame, l);
  if (frame[l] != (uint8_t) crc || frame[l + 1] != (uint8_t) (crc >> 8)) {
    sim_trace_frame("display->motor", frame, len, "motor: CRC error");
    return;
  }
  if (m.rx_pending) {
    sim_trace_frame("display->motor", frame, len, "motor: dropped, previous frame not processed");
    return;
  }
  memcpy(m.rx, frame, l + 2);
  m.rx_pending = 1;
}

void sim_motor_tick_1ms(void) {
  /* wheel sensor ticks: distance per ms / perimeter */
  if (sim_motor_in.speed_x10 > 0 && m.wheel_perimeter_mm > 0)
    m.wheel_ticks += (double) sim_motor_in.speed_x10 / (36.0 * m.wheel_perimeter_mm);
  if (m.wheel_ticks >= 16777216.0)
    m.wheel_ticks -= 16777216.0;

  if (m.init_delay_running && (sim_ms - m.config_time) >= INIT_DELAY_MS) {
    m.init_delay_running = 0;
    m.init_status = 2;
    m.not_init = 0;
  }

  if (m.tx_pending && sim_ms >= m.tx_deliver_at) {
    m.tx_pending = 0;
    if (sim_motor_in.link)
      sim_uart_from_motor(m.tx, m.tx_len);
  }

  if ((sim_ms % SLOT_MS) != SLOT_PHASE_MS)
    return;

  if (m.rx_pending) {
    m.rx_pending = 0;
    m.first_contact = 1;
    m.empty_slots = 0;
    process_frame(m.rx);
  } else if (!m.first_contact) {
    if (sim_motor_in.link)
      send(NULL, FRAME_ALIVE, 0);
  } else if (++m.empty_slots > COMM_LOSS_SLOTS && !m.comm_loss) {
    m.comm_loss = 1;
    sim_log("motor: no valid display frame for %d slots, communication loss latched (system state bit 5)",
            m.empty_slots);
  }
}
