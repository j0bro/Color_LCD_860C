/*
 * 860C display UI simulator - virtual-time scheduler, boot sequence and power.
 *
 * Mirrors firmware/860C_850C/src/main.c (init order and the 20 ms main loop)
 * and timers.c (1 ms SysTick, 100 ms TIM4 tick) on a cooperative virtual clock.
 *
 * Released under the GPL License, Version 3
 */
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "sim_internal.h"

#include "pins.h"
#include "timers.h"
#include "timer.h"
#include "usart1.h"
#include "rtc.h"
#include "lcd.h"
#include "eeprom.h"
#include "screen.h"
#include "mainscreen.h"
#include "state.h"

void adc_init(void); /* declared locally in main.c on hardware */

uint32_t sim_ms;
sim_config_t sim_cfg;
int sim_powered;
int sim_tim4_enabled;
int sim_trace_uart;

static jmp_buf power_jmp;
static int power_jmp_armed;
static uint32_t tim4_count;
static uint32_t main_loop_last; /* ui32_ms_loop_counter_1 in main() */
static int reboot_requested;
static int quit_requested;
static int timescale = 1;
static int off_message_shown;

void sim_log(const char *fmt, ...) {
  va_list ap;
  printf("[sim %7u.%03us] ", (unsigned) (sim_ms / 1000), (unsigned) (sim_ms % 1000));
  va_start(ap, fmt);
  vprintf(fmt, ap);
  va_end(ap);
  printf("\n");
  fflush(stdout);
}

void sim_request_reboot(void) { reboot_requested = 1; }
void sim_request_quit(void) { quit_requested = 1; }
int sim_reboot_requested(void) { return reboot_requested; }
int sim_quit_requested(void) { return quit_requested; }
int sim_is_powered(void) { return sim_powered; }
uint32_t sim_now_ms(void) { return sim_ms; }
int sim_timescale(void) { return timescale; }

void sim_set_timescale(int factor) {
  if (factor < 1) factor = 1;
  if (factor > 100) factor = 100;
  timescale = factor;
}

/* Called by system_power(0): the power latch is released. On hardware the
 * supply drops and the CPU stops inside lcd_power_off()'s while(1). Here we
 * leave the firmware call stack and stop scheduling firmware code. */
void sim_power_cut(void) {
  sim_powered = 0;
  sim_flash_save();
  sim_log("display powered off by firmware (power latch released)");
  if (power_jmp_armed)
    longjmp(power_jmp, 1);
}

static void boot(void) {
  /* Same order as main() in firmware/860C_850C/src/main.c */
  pins_init();
  adc_init();
  system_power(1);
  systick_init();
  usart1_init();
  eeprom_init();
  rtc_init();
  timer3_init(); /* drives LCD backlight */
  lcd_init();
  timer4_init();
  screen_init();

  screenShow(&bootScreen);
}

int sim_init(const sim_config_t *cfg) {
  sim_cfg = *cfg;
  sim_ms = 0;
  tim4_count = 0;
  main_loop_last = 0;

  sim_flash_boot();
  sim_motor_defaults();
  sim_motor_power_on();

  power_jmp_armed = 1;
  if (setjmp(power_jmp) == 0)
    boot();
  power_jmp_armed = 0;
  return 0;
}

void sim_shutdown(void) {
  if (sim_powered)
    sim_flash_save();
}

/* One millisecond of virtual time. Interrupt-like work first, then the main loop. */
static void step_1ms(void) {
  sim_ms++;
  if (!sim_powered)
    return;

  sim_motor_tick_1ms(); /* UART slot of the motor, frame hand-over to the RX buffer */

  if ((sim_ms % 1000) == 0)
    sim_rtc_tick_1s(); /* RTC_IRQHandler */

  if (sim_tim4_enabled) {
    if (++tim4_count >= 100) { /* TIM4_IRQHandler */
      tim4_count = 0;
      rt_processing();
    }
  }

  uint32_t now = get_time_base_counter_1ms();
  if ((now - main_loop_last) > 20) { /* every 20ms (strictly more than 20) */
    main_loop_last = now;
    main_idle();
  }
}

void sim_advance(uint32_t ms) {
  volatile uint32_t remaining = ms;

  power_jmp_armed = 1;
  if (setjmp(power_jmp) != 0) {
    /* firmware cut its power; continue with firmware stopped */
  }
  while (remaining > 0 && !quit_requested) {
    sim_cmd_run_due();
    if (quit_requested)
      break;
    step_1ms();
    remaining = remaining - 1;
  }
  power_jmp_armed = 0;
  sim_cmd_run_due();
  sim_flash_flush_if_dirty();
}

void sim_button_off_press(void) {
  if (!off_message_shown && sim_cfg.headless) {
    sim_log("display is off: a new headless run with the same --flash file is the next power-on");
    off_message_shown = 1;
  }
  if (!sim_cfg.headless)
    sim_request_reboot();
}

int sim_backlight_permille(void) {
  if (!sim_powered)
    return 0;
  uint32_t v = sim_tim3_compare2;
  if (v > 40000)
    v = 40000;
  return (int) (v * 1000 / 40000);
}

const uint16_t *sim_framebuffer(void) { return &sim_fb[0][0]; }

static const char *error_name(void) {
  static char buf[32];
  if (sim_motor_in.undervoltage)
    return "undervoltage";
  if (!sim_motor_in.error_bits)
    return "none";
  for (int b = 1; b <= 7; b++)
    if (sim_motor_in.error_bits & (1 << b)) {
      snprintf(buf, sizeof buf, "e0%d", b + 1);
      return buf;
    }
  return "none";
}

const char *sim_status_line(void) {
  static char buf[256];
  snprintf(buf, sizeof buf,
           "%s t=%u.%us | motor %s | screen %s | backlight %d%% | %d.%d km/h %d.%d V | err %s | x%d",
           sim_powered ? "ON" : "OFF", (unsigned) (sim_ms / 1000), (unsigned) ((sim_ms % 1000) / 100),
           sim_motor_state_name(g_motor_init_state), sim_screen_name(), sim_backlight_permille() / 10,
           sim_motor_in.speed_x10 / 10, sim_motor_in.speed_x10 % 10, sim_motor_in.voltage_x10 / 10,
           sim_motor_in.voltage_x10 % 10, error_name(), timescale);
  return buf;
}

const char *sim_status_json(void) {
  static char buf[640];
  snprintf(buf, sizeof buf,
           "{\"powered\":%d,\"t\":%u,\"motor\":\"%s\",\"screen\":\"%s\",\"backlight\":%d,"
           "\"timescale\":%d,\"speed_x10\":%d,\"cadence\":%d,\"torque\":%d,\"voltage_x10\":%d,"
           "\"current_x10\":%d,\"temperature\":%d,\"throttle\":%d,\"brake\":%d,\"error\":\"%s\","
           "\"link\":%d,\"light\":%d,\"version\":\"%d.%d.%d\",\"queue\":%d,"
           "\"ui_speed_x10\":%u,\"ui_voltage_x10\":%u,\"ui_odometer_x10\":%lu,\"ui_error_states\":%u,\"ui_assist\":%u,"
           "\"buttons\":[%d,%d,%d,%d]}",
           sim_powered, (unsigned) sim_ms, sim_motor_state_name(g_motor_init_state), sim_screen_name(),
           sim_backlight_permille(), timescale, sim_motor_in.speed_x10, sim_motor_in.cadence_rpm,
           sim_motor_in.torque_delta, sim_motor_in.voltage_x10, sim_motor_in.current_x10,
           sim_motor_in.temperature_c, sim_motor_in.throttle, sim_motor_in.brake, error_name(),
           sim_motor_in.link, sim_light_sensor_adc, sim_motor_in.version[0], sim_motor_in.version[1],
           sim_motor_in.version[2], sim_queue_pending(), (unsigned) ui_vars.ui16_wheel_speed_x10,
           (unsigned) ui_vars.ui16_battery_voltage_filtered_x10, (unsigned long) ui_vars.ui32_odometer_x10,
           (unsigned) ui_vars.ui8_error_states, (unsigned) ui_vars.ui8_assist_level, sim_button_is_down(0), sim_button_is_down(1),
           sim_button_is_down(2), sim_button_is_down(3));
  return buf;
}
