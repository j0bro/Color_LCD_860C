/*
 * 860C display UI simulator - API between the simulator core and the front ends.
 *
 * The core (sim_*.c) is compiled with the firmware's ARM type rules
 * (-funsigned-char -fshort-enums). The front ends are not, so this header uses
 * only int-sized types and no firmware headers.
 *
 * Released under the GPL License, Version 3
 */
#ifndef SIM_API_H
#define SIM_API_H

#include <stdint.h>

#define SIM_LCD_WIDTH  320
#define SIM_LCD_HEIGHT 480

#define SIM_BUTTON_ONOFF 0
#define SIM_BUTTON_UP    1
#define SIM_BUTTON_DOWN  2
#define SIM_BUTTON_M     3
#define SIM_BUTTON_COUNT 4

/* Who holds a button; the pin is low while any source holds it. */
#define SIM_SOURCE_COMMAND  0
#define SIM_SOURCE_KEYBOARD 1
#define SIM_SOURCE_POINTER  2

typedef struct {
  const char *flash_path; /* NULL: no persistent storage (web build ignores it) */
  int fresh;              /* 1: erase the stored flash image before boot */
  int rtc_minutes;        /* >= 0: RTC time of day at boot in minutes; -1: stored / first boot */
  int headless;           /* 1: headless run (no reboot, messages on stdout) */
} sim_config_t;

int sim_init(const sim_config_t *cfg);
void sim_shutdown(void); /* saves the backup domain (RTC) on exit */

/* Advance virtual time; also drains the command queue. */
void sim_advance(uint32_t ms);
uint32_t sim_now_ms(void);

/* Queue one or more commands (separated by newlines or ';').
 * Returns 0 on success, -1 on a parse error (see sim_last_error()). */
int sim_command(const char *text);
const char *sim_last_error(void);
int sim_queue_pending(void); /* commands or waits still queued */
int sim_command_failures(void); /* commands that failed while executing (expect, screenshot, ...) */

void sim_button(int button, int source, int pressed);
int sim_button_is_down(int button);

int sim_is_powered(void);
int sim_reboot_requested(void); /* power-on press while off, or eeprom-reset */
int sim_quit_requested(void);
int sim_timescale(void);

const uint16_t *sim_framebuffer(void); /* SIM_LCD_WIDTH x SIM_LCD_HEIGHT RGB565 */
int sim_backlight_permille(void);      /* 0..1000 from the TIM3 compare value */

/* Status for the window title (line) and the web page (JSON). */
const char *sim_status_line(void);
const char *sim_status_json(void);

/* Panel text with the firmware's 10x16 font (10 px per character). */
int sim_text_width(const char *s);
void sim_draw_text(uint32_t *buf, int stride, int buf_w, int buf_h, int x, int y, const char *s, uint32_t color);

#endif
