/*
 * 860C display UI simulator - text for the front-end panel, drawn with the
 * firmware's own uGUI FONT_10X16 bitmap (1 bit per pixel, LSB first).
 *
 * Released under the GPL License, Version 3
 */
#include <string.h>

#include "sim_internal.h"
#include "ugui.h"

int sim_text_width(const char *s) { return (int) strlen(s) * FONT_10X16.char_width; }

void sim_draw_text(uint32_t *buf, int stride, int buf_w, int buf_h, int x, int y, const char *s, uint32_t color) {
  const UG_FONT *font = &FONT_10X16;
  int bytes_per_row = (font->char_width + 7) / 8;
  for (; *s; s++, x += font->char_width) {
    unsigned c = (unsigned char) *s;
    if (c < font->start_char || c > font->end_char)
      continue;
    const unsigned char *glyph = font->p + (c - font->start_char) * font->char_height * bytes_per_row;
    for (int row = 0; row < font->char_height; row++) {
      for (int col = 0; col < font->char_width; col++) {
        if (glyph[row * bytes_per_row + col / 8] & (1 << (col % 8))) {
          int px = x + col, py = y + row;
          if (px >= 0 && py >= 0 && px < buf_w && py < buf_h)
            buf[py * stride + px] = color;
        }
      }
    }
  }
}
