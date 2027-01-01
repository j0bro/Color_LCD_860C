/*
 * 860C display UI simulator - LCD frame buffer and uGUI driver.
 *
 * Replaces firmware/860C_850C/src/ugui_driver/ugui_display_8x0c.c: same uGUI
 * setup (pixel set plus the FILL_FRAME, DRAW_LINE and FILL_AREA accelerators)
 * with the same transparent-color handling, drawing into a 320x480 RGB565
 * frame buffer instead of the ILI9481/ST7796 bus.
 *
 * Released under the GPL License, Version 3
 */
#include "sim_internal.h"

#include "ugui.h"
#include "ugui_driver/ugui_display_8x0c.h"

UG_GUI gui;
uint16_t sim_fb[SIM_LCD_HEIGHT][SIM_LCD_WIDTH];
uint32_t sim_lcd_out_of_bounds;

typedef void (*PushPixelFn)(UG_COLOR);

/* Window for FILL_AREA pixel pushes (like the controller's column/page window). */
static int win_x1, win_y1, win_x2, win_y2, win_x, win_y;

static inline void put(int x, int y, UG_COLOR c) {
  if (x < 0 || y < 0 || x >= SIM_LCD_WIDTH || y >= SIM_LCD_HEIGHT) {
    sim_lcd_out_of_bounds++;
    return;
  }
  sim_fb[y][x] = c;
}

void lcd_pixel_set(UG_S16 i16_x, UG_S16 i16_y, UG_COLOR ui32_color) {
  if (ui32_color == C_TRANSPARENT)
    return;
  put(i16_x, i16_y, ui32_color);
}

static void push_pixel_850(UG_COLOR c) {
  if (c == C_TRANSPARENT)
    c = C_BLACK; /* as the hardware driver: transparent becomes black */

  put(win_x, win_y, c);
  if (++win_x > win_x2) {
    win_x = win_x1;
    if (++win_y > win_y2)
      win_y = win_y1;
  }
}

PushPixelFn HW_FillArea(UG_S16 x1, UG_S16 y1, UG_S16 x2, UG_S16 y2) {
  win_x1 = x1;
  win_y1 = y1;
  win_x2 = x2;
  win_y2 = y2;
  win_x = x1;
  win_y = y1;
  return push_pixel_850;
}

UG_RESULT HW_FillFrame(UG_S16 x1, UG_S16 y1, UG_S16 x2, UG_S16 y2, UG_COLOR ui32_color) {
  if (ui32_color == C_TRANSPARENT)
    return UG_RESULT_OK;

  UG_S16 temp;
  if (x2 < x1) {
    temp = x2;
    x2 = x1;
    x1 = temp;
  }
  if (y2 < y1) {
    temp = y2;
    y2 = y1;
    y1 = temp;
  }

  for (int y = y1; y <= y2; y++)
    for (int x = x1; x <= x2; x++)
      put(x, y, ui32_color);

  return UG_RESULT_OK;
}

UG_RESULT HW_DrawLine(UG_S16 x1, UG_S16 y1, UG_S16 x2, UG_S16 y2, UG_COLOR c) {
  if (c == C_TRANSPARENT)
    return UG_RESULT_OK;

  if ((x1 < 0) || (x1 >= DISPLAY_WIDTH) || (y1 < 0) || (y1 >= DISPLAY_HEIGHT))
    return UG_RESULT_FAIL;
  if ((x2 < 0) || (x2 >= DISPLAY_WIDTH) || (y2 < 0) || (y2 >= DISPLAY_HEIGHT))
    return UG_RESULT_FAIL;

  /* vertical or horizontal lines are drawn here, others by uGUI */
  if ((x1 == x2) || (y1 == y2))
    return HW_FillFrame(x1, y1, x2, y2, c);

  return UG_RESULT_FAIL;
}

lcd_IC_t display_8x0C_lcd_init(void) {
  for (int y = 0; y < SIM_LCD_HEIGHT; y++)
    for (int x = 0; x < SIM_LCD_WIDTH; x++)
      sim_fb[y][x] = 0;

  UG_Init(&gui, lcd_pixel_set, DISPLAY_WIDTH, DISPLAY_HEIGHT);
  UG_DriverRegister(DRIVER_FILL_FRAME, (void *) HW_FillFrame);
  UG_DriverRegister(DRIVER_DRAW_LINE, (void *) HW_DrawLine);
  UG_DriverRegister(DRIVER_FILL_AREA, (void *) HW_FillArea);

  return LCD_ILI9481;
}
