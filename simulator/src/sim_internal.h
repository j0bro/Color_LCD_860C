/*
 * 860C display UI simulator - internal interfaces of the simulator core.
 * Only for the sim_*.c units, which are compiled with the firmware flags.
 *
 * Released under the GPL License, Version 3
 */
#ifndef SIM_INTERNAL_H
#define SIM_INTERNAL_H

#include <stdint.h>
#include <stddef.h>
#include "sim_api.h"

/* ---- core (sim_core.c) ---- */
extern uint32_t sim_ms;            /* virtual ms since the simulated power-on */
extern sim_config_t sim_cfg;
extern int sim_powered;
extern int sim_tim4_enabled;
extern int sim_trace_uart;
void sim_log(const char *fmt, ...);
void sim_request_reboot(void);
void sim_request_quit(void);
void sim_set_timescale(int factor);
void sim_power_cut(void); /* does not return when called from firmware code */
void sim_button_off_press(void); /* ON/OFF pressed while the display is off */

/* ---- hardware (sim_hw.c) ---- */
extern uint16_t sim_tim3_compare2;
extern uint16_t sim_light_sensor_adc;
uint32_t sim_rtc_counter(void);
void sim_rtc_tick_1s(void);
void sim_rtc_boot(uint32_t counter_at_boot, int configured);
int sim_rtc_configured(void);

/* ---- LCD (sim_lcd.c) ---- */
extern uint16_t sim_fb[SIM_LCD_HEIGHT][SIM_LCD_WIDTH];
extern uint32_t sim_lcd_out_of_bounds;

/* ---- flash EEPROM and backup domain (sim_flash.c) ---- */
#define SIM_FLASH_PAGE_HALFWORDS 1024
#define SIM_FLASH_BYTES (2 * SIM_FLASH_PAGE_HALFWORDS * 2)
void sim_flash_boot(void);          /* load persistent blob, set up RTC backup domain */
void sim_flash_erase_storage(void); /* erase flash image and backup domain, persist */
void sim_flash_save(void);          /* persist flash image + backup domain now */
void sim_flash_flush_if_dirty(void);

/* ---- persistence backend (sim_persist.c) ---- */
int sim_persist_load(uint8_t *buf, size_t len); /* returns bytes read, 0 if none */
void sim_persist_save(const uint8_t *buf, size_t len);
int64_t sim_host_epoch_seconds(void);
void sim_platform_after_screenshot(const char *path);

/* ---- UART (sim_uart.c) ---- */
void sim_uart_reset(void);
void sim_uart_from_motor(const uint8_t *frame, int len); /* frame-level hand-over */
void sim_trace_frame(const char *dir, const uint8_t *frame, int len, const char *note);
uint16_t sim_crc16_modbus(const uint8_t *data, int len); /* independent of utils.c crc16() */

/* ---- motor model (sim_motor.c) ---- */
typedef struct {
  int speed_x10;         /* wheel speed, km/h x10 */
  int cadence_rpm;
  int torque_delta;      /* pedal torque delta, ADC steps */
  int voltage_x10;       /* battery voltage, V x10 */
  int current_x10;       /* battery current, A x10 */
  int motor_current_x10; /* motor current, A x10; -1 = same as battery current */
  int temperature_c;
  int throttle;          /* 0..255 */
  int brake;
  int error_bits;        /* injected system-state bits (b1..b7) */
  int undervoltage;      /* injected undervoltage shutdown */
  int link;              /* 1 = UART connected */
  int version[3];
} sim_motor_inputs_t;
extern sim_motor_inputs_t sim_motor_in;
void sim_motor_defaults(void);
void sim_motor_power_on(void);
void sim_motor_tick_1ms(void);
void sim_motor_receive(const uint8_t *frame, int len);
int sim_motor_system_state(void);

/* ---- commands (sim_cmd.c) ---- */
void sim_cmd_run_due(void);
const char *sim_motor_state_name(int state);
const char *sim_screen_name(void);

/* ---- PNG (sim_png.c) ---- */
int sim_png_write_rgb565(const char *path, const uint16_t *pixels, int width, int height);

#endif
