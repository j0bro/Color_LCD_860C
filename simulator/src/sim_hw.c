/*
 * 860C display UI simulator - simulated MCU peripherals used by the UI code.
 *
 * Replaces pins.c, adc.c, timers.c and rtc.c of firmware/860C_850C/src and the
 * few SPL calls the UI code makes directly (GPIO_ReadInputDataBit,
 * TIM_SetCompare2, RTC_GetCounter). Peripheral pointers such as GPIOC or TIM3
 * are compared, never dereferenced.
 *
 * Released under the GPL License, Version 3
 */
#include <stdio.h>

#include "sim_internal.h"

#include "stm32f10x.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_tim.h"
#include "stm32f10x_rtc.h"
#include "pins.h"
#include "timers.h"
#include "rtc.h"
#include "adc.h"
#include "timer.h"

#define SECONDS_IN_DAY 86400

uint16_t sim_tim3_compare2;
uint16_t sim_light_sensor_adc = 2500; /* 860C light sensor: dark 4090, light 1150 */

static uint8_t button_sources[SIM_BUTTON_COUNT]; /* bit per SIM_SOURCE_* */
static uint32_t systick_start;
static int systick_running;

/* ---------------- pins.c ---------------- */

void pins_init(void) {
  /* buttons are inputs with external pull-ups: released = 1 */
}

void system_power(uint32_t ui32_state) {
  if (ui32_state) {
    sim_powered = 1;
  } else {
    sim_power_cut();
  }
}

/* ---------------- buttons (GPIO) ---------------- */

void sim_button(int button, int source, int pressed) {
  if (button < 0 || button >= SIM_BUTTON_COUNT || source < 0 || source > 7)
    return;
  int was_down = button_sources[button] != 0;
  if (pressed)
    button_sources[button] |= (uint8_t) (1u << source);
  else
    button_sources[button] &= (uint8_t) ~(1u << source);
  if (button == SIM_BUTTON_ONOFF && pressed && !was_down && !sim_powered)
    sim_button_off_press();
}

int sim_button_is_down(int button) {
  if (button < 0 || button >= SIM_BUTTON_COUNT)
    return 0;
  return button_sources[button] != 0;
}

/* Active-low: a held button reads 0. Pin map from pins.h of the selected variant. */
uint8_t GPIO_ReadInputDataBit(GPIO_TypeDef *GPIOx, uint16_t GPIO_Pin) {
  if (GPIOx == BUTTON_ONOFF__PORT && GPIO_Pin == BUTTON_ONOFF__PIN)
    return sim_button_is_down(SIM_BUTTON_ONOFF) ? 0 : 1;
  if (GPIOx == BUTTON_UP__PORT && GPIO_Pin == BUTTON_UP__PIN)
    return sim_button_is_down(SIM_BUTTON_UP) ? 0 : 1;
  if (GPIOx == BUTTON_DOWN__PORT && GPIO_Pin == BUTTON_DOWN__PIN)
    return sim_button_is_down(SIM_BUTTON_DOWN) ? 0 : 1;
  if (GPIOx == BUTTON_M__PORT && GPIO_Pin == BUTTON_M__PIN)
    return sim_button_is_down(SIM_BUTTON_M) ? 0 : 1;
  sim_log("warning: GPIO_ReadInputDataBit on an unsimulated pin (0x%04x)", GPIO_Pin);
  return 1;
}

/* ---------------- adc.c ---------------- */

void adc_init(void) {}

uint16_t adc_light_sensor_get(void) { return sim_light_sensor_adc; }

/* ---------------- timers.c ---------------- */

void systick_init(void) {
  systick_start = sim_ms;
  systick_running = 1;
}

uint32_t get_time_base_counter_1ms(void) {
  return systick_running ? sim_ms - systick_start : 0;
}

void timer3_init(void) { sim_tim3_compare2 = 0; }

void TIM_SetCompare2(TIM_TypeDef *TIMx, uint16_t Compare2) {
  if (TIMx == TIM3)
    sim_tim3_compare2 = Compare2;
}

void timer4_init(void) { sim_tim4_enabled = 1; }
void Display850C_rt_processing_stop(void) { sim_tim4_enabled = 0; }
void Display850C_rt_processing_start(void) { sim_tim4_enabled = 1; }

/* ---------------- rtc.c ----------------
 * The RTC counter is rtc_base + virtual seconds since power-on. The backup
 * register BKP_DR1 (CONFIGURATION_DONE) is kept in the persistent blob. */

uint32_t ui32_seconds_since_startup = 0;
uint32_t ui32_seconds_at_startup = 0;

static uint32_t rtc_base;
static int rtc_configured_flag;

void sim_rtc_boot(uint32_t counter_at_boot, int configured) {
  rtc_base = counter_at_boot;
  rtc_configured_flag = configured;
}

int sim_rtc_configured(void) { return rtc_configured_flag; }

uint32_t sim_rtc_counter(void) { return rtc_base + sim_ms / 1000; }

uint32_t RTC_GetCounter(void) { return sim_rtc_counter(); }

static void rtc_set_counter(uint32_t value) { rtc_base = value - sim_ms / 1000; }

void rtc_init(void) {
  if (!rtc_configured_flag) {
    /* first power-on of the backup domain: firmware sets 0h0m */
    rtc_time_t rtc_time = {.ui8_hours = 0, .ui8_minutes = 0};
    rtc_set_time(&rtc_time);
    rtc_configured_flag = 1;
    sim_flash_save();
  }

  ui32_seconds_at_startup = RTC_GetCounter();

  if ((RTC_GetCounter() / SECONDS_IN_DAY) != 0)
    rtc_set_counter(RTC_GetCounter() % SECONDS_IN_DAY);
}

void sim_rtc_tick_1s(void) {
  if ((RTC_GetCounter() / SECONDS_IN_DAY) != 0)
    rtc_set_counter(RTC_GetCounter() % SECONDS_IN_DAY);
  ui32_seconds_since_startup++;
}

void rtc_set_time(rtc_time_t *rtc_time) {
  rtc_set_counter((((uint32_t) rtc_time->ui8_hours) * 3600) + (((uint32_t) rtc_time->ui8_minutes) * 60));
  sim_flash_save();
}

rtc_time_t *rtc_get_time(void) {
  uint32_t ui32_temp;
  static rtc_time_t rtc_time;

  ui32_temp = RTC_GetCounter() % SECONDS_IN_DAY;
  rtc_time.ui8_hours = ui32_temp / 3600;
  rtc_time.ui8_minutes = (ui32_temp % 3600) / 60;

  return &rtc_time;
}

rtc_time_t *rtc_get_time_since_startup(void) {
  uint32_t ui32_temp;
  static rtc_time_t rtc_time;

  ui32_temp = ui32_seconds_since_startup % SECONDS_IN_DAY;
  rtc_time.ui8_hours = ui32_temp / 3600;
  rtc_time.ui8_minutes = (ui32_temp % 3600) / 60;

  return &rtc_time;
}
