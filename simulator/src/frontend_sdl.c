/*
 * 860C display UI simulator - SDL2 front end, shared by the native desktop
 * build and the WebAssembly (Emscripten) build.
 *
 * Shows the 320x480 frame buffer with backlight dimming and a button panel,
 * maps keys and pointer to the ON/OFF, UP, DOWN and M pins, and advances
 * virtual time with real time x time scale.
 *
 * Released under the GPL License, Version 3
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#include <poll.h>
#include <unistd.h>
#endif

#include "sim_api.h"

#define PANEL_W 160
#define VIEW_W (SIM_LCD_WIDTH + PANEL_W)
#define VIEW_H SIM_LCD_HEIGHT
#define MAX_FRAME_MS 250

#define COLOR_PANEL 0xFF1C1C1Cu
#define COLOR_BUTTON 0xFF3A3A3Au
#define COLOR_PRESSED 0xFF1F7AE0u
#define COLOR_BORDER 0xFF8A8A8Au
#define COLOR_TEXT 0xFFFFFFFFu
#define COLOR_DIM_TEXT 0xFFA0A0A0u

typedef struct {
  int button;
  const char *label;
  const char *keys;
  SDL_Rect rect; /* panel button area in view coordinates */
} panel_button_t;

static panel_button_t panel_buttons[SIM_BUTTON_COUNT] = {
    {SIM_BUTTON_UP, "UP", "Up arrow", {SIM_LCD_WIDTH + 10, 36, PANEL_W - 20, 56}},
    {SIM_BUTTON_ONOFF, "ON/OFF", "Enter / O", {SIM_LCD_WIDTH + 10, 102, PANEL_W - 20, 56}},
    {SIM_BUTTON_M, "M", "M / Space", {SIM_LCD_WIDTH + 10, 168, PANEL_W - 20, 56}},
    {SIM_BUTTON_DOWN, "DOWN", "Down arrow", {SIM_LCD_WIDTH + 10, 234, PANEL_W - 20, 56}},
};

static SDL_Window *window;
static SDL_Surface *view;
static int scale = 2;
static int pointer_button = -1;
static uint32_t last_ticks;
static uint32_t last_title_ticks;
static int screenshot_count;

#ifndef __EMSCRIPTEN__
static int stdin_open = 1;
static char stdin_line[1024];
static size_t stdin_len;
static char **saved_argv;
static int saved_argc;
#endif

static void queue(const char *cmd) {
  if (sim_command(cmd) != 0)
    fprintf(stderr, "%s\n", sim_last_error());
}

static void fill_rect(uint32_t *px, int stride, SDL_Rect r, uint32_t color) {
  for (int y = r.y; y < r.y + r.h; y++)
    for (int x = r.x; x < r.x + r.w; x++)
      px[y * stride + x] = color;
}

static void frame_rect(uint32_t *px, int stride, SDL_Rect r, uint32_t color) {
  for (int x = r.x; x < r.x + r.w; x++) {
    px[r.y * stride + x] = color;
    px[(r.y + r.h - 1) * stride + x] = color;
  }
  for (int y = r.y; y < r.y + r.h; y++) {
    px[y * stride + r.x] = color;
    px[y * stride + r.x + r.w - 1] = color;
  }
}

static void text_centered(uint32_t *px, int stride, SDL_Rect r, int y, const char *s, uint32_t color) {
  int x = r.x + (r.w - sim_text_width(s)) / 2;
  sim_draw_text(px, stride, VIEW_W, VIEW_H, x, y, s, color);
}

static void draw_lcd(uint32_t *px, int stride) {
  const uint16_t *fb = sim_framebuffer();
  /* Backlight: 0.25 + 0.75 * duty, black while powered off. */
  uint32_t f256 = sim_is_powered() ? 64 + (uint32_t) sim_backlight_permille() * 192 / 1000 : 0;
  for (int y = 0; y < SIM_LCD_HEIGHT; y++) {
    const uint16_t *src = fb + y * SIM_LCD_WIDTH;
    uint32_t *dst = px + y * stride;
    for (int x = 0; x < SIM_LCD_WIDTH; x++) {
      uint16_t c = src[x];
      uint32_t r = ((c >> 11) & 0x1F), g = ((c >> 5) & 0x3F), b = (c & 0x1F);
      r = (r << 3) | (r >> 2);
      g = (g << 2) | (g >> 4);
      b = (b << 3) | (b >> 2);
      dst[x] = 0xFF000000u | ((r * f256 >> 8) << 16) | ((g * f256 >> 8) << 8) | (b * f256 >> 8);
    }
  }
}

static void draw_panel(uint32_t *px, int stride) {
  SDL_Rect panel = {SIM_LCD_WIDTH, 0, PANEL_W, VIEW_H};
  fill_rect(px, stride, panel, COLOR_PANEL);
  text_centered(px, stride, panel, 10, "860C sim", COLOR_TEXT);

  for (int i = 0; i < SIM_BUTTON_COUNT; i++) {
    panel_button_t *b = &panel_buttons[i];
    int down = sim_button_is_down(b->button);
    fill_rect(px, stride, b->rect, down ? COLOR_PRESSED : COLOR_BUTTON);
    frame_rect(px, stride, b->rect, COLOR_BORDER);
    text_centered(px, stride, b->rect, b->rect.y + 10, b->label, COLOR_TEXT);
    text_centered(px, stride, b->rect, b->rect.y + 32, b->keys, COLOR_DIM_TEXT);
  }

  /* Short status: the window title and the web page show the full status. */
  char line[32];
  int y = 306;
  snprintf(line, sizeof line, "%s x%d", sim_is_powered() ? "ON" : "OFF", sim_timescale());
  sim_draw_text(px, stride, VIEW_W, VIEW_H, SIM_LCD_WIDTH + 10, y, line, COLOR_TEXT);
  y += 20;
  snprintf(line, sizeof line, "t %u s", (unsigned) (sim_now_ms() / 1000));
  sim_draw_text(px, stride, VIEW_W, VIEW_H, SIM_LCD_WIDTH + 10, y, line, COLOR_TEXT);
  y += 28;
  static const char *help[] = {"W/S speed", "D/A cadence", "T/G torque", "B brake", "E error", "K link", "F time x"};
  for (size_t i = 0; i < sizeof help / sizeof help[0]; i++, y += 17)
    sim_draw_text(px, stride, VIEW_W, VIEW_H, SIM_LCD_WIDTH + 10, y, help[i], COLOR_DIM_TEXT);
}

static void render(void) {
  SDL_LockSurface(view);
  uint32_t *px = view->pixels;
  int stride = view->pitch / 4;
  draw_lcd(px, stride);
  draw_panel(px, stride);
  SDL_UnlockSurface(view);

  SDL_Surface *win = SDL_GetWindowSurface(window);
  if (!win)
    return;
  SDL_Rect dst = {0, 0, VIEW_W * scale, VIEW_H * scale};
  if (scale == 1)
    SDL_BlitSurface(view, NULL, win, NULL);
  else
    SDL_BlitScaled(view, NULL, win, &dst);
  SDL_UpdateWindowSurface(window);
}

static int key_button(SDL_Keycode k) {
  switch (k) {
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
    case SDLK_o: return SIM_BUTTON_ONOFF;
    case SDLK_UP: return SIM_BUTTON_UP;
    case SDLK_DOWN: return SIM_BUTTON_DOWN;
    case SDLK_m:
    case SDLK_SPACE: return SIM_BUTTON_M;
    default: return -1;
  }
}

static const char *key_command(SDL_Keycode k) {
  switch (k) {
    case SDLK_w: return "speed +1";
    case SDLK_s: return "speed -1";
    case SDLK_d: return "cadence +10";
    case SDLK_a: return "cadence -10";
    case SDLK_t: return "torque +20";
    case SDLK_g: return "torque -20";
    case SDLK_b: return "brake toggle";
    case SDLK_e: return "error next";
    case SDLK_k: return "link toggle";
    case SDLK_l: return "light toggle";
    case SDLK_f: return "timescale next";
    default: return NULL;
  }
}

static void release_all(int source) {
  for (int b = 0; b < SIM_BUTTON_COUNT; b++)
    sim_button(b, source, 0);
  if (source == SIM_SOURCE_POINTER)
    pointer_button = -1;
}

static int handle_events(void) {
  SDL_Event ev;
  while (SDL_PollEvent(&ev)) {
    switch (ev.type) {
      case SDL_QUIT: return 0;
      case SDL_KEYDOWN:
      case SDL_KEYUP: {
        int down = ev.type == SDL_KEYDOWN;
        SDL_Keycode k = ev.key.keysym.sym;
        int b = key_button(k);
        if (b >= 0) {
          sim_button(b, SIM_SOURCE_KEYBOARD, down);
        } else if (down && !ev.key.repeat) {
#ifndef __EMSCRIPTEN__
          if (k == SDLK_ESCAPE)
            return 0;
#endif
          if (k == SDLK_p) {
            char cmd[64];
            snprintf(cmd, sizeof cmd, "screenshot sim860c-%03d.png", ++screenshot_count);
            queue(cmd);
          } else if (key_command(k)) {
            queue(key_command(k));
          }
        } else if (down && key_command(k) && k != SDLK_b && k != SDLK_e && k != SDLK_k && k != SDLK_l && k != SDLK_f) {
          queue(key_command(k)); /* auto-repeat for the up/down value keys */
        }
        break;
      }
      case SDL_MOUSEBUTTONDOWN:
        if (ev.button.button == SDL_BUTTON_LEFT) {
          int x = ev.button.x / scale, y = ev.button.y / scale;
          for (int i = 0; i < SIM_BUTTON_COUNT; i++) {
            SDL_Point p = {x, y};
            if (SDL_PointInRect(&p, &panel_buttons[i].rect)) {
              pointer_button = panel_buttons[i].button;
              sim_button(pointer_button, SIM_SOURCE_POINTER, 1);
            }
          }
        }
        break;
      case SDL_MOUSEBUTTONUP:
        if (ev.button.button == SDL_BUTTON_LEFT)
          release_all(SIM_SOURCE_POINTER);
        break;
      case SDL_WINDOWEVENT:
        if (ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
          release_all(SIM_SOURCE_KEYBOARD);
          release_all(SIM_SOURCE_POINTER);
        }
        break;
      default: break;
    }
  }
  return 1;
}

#ifndef __EMSCRIPTEN__
/* Commands typed on standard input, read without blocking the frame loop. */
static void poll_stdin(void) {
  while (stdin_open) {
    struct pollfd p = {0, POLLIN, 0};
    if (poll(&p, 1, 0) <= 0 || !(p.revents & (POLLIN | POLLHUP)))
      return;
    char c;
    ssize_t n = read(0, &c, 1);
    if (n <= 0) {
      stdin_open = 0;
      return;
    }
    if (c == '\n') {
      stdin_line[stdin_len] = 0;
      queue(stdin_line);
      stdin_len = 0;
    } else if (stdin_len + 1 < sizeof stdin_line) {
      stdin_line[stdin_len++] = c;
    }
  }
}

static void restart_process(void) {
  /* Power on again: a new process with fresh firmware RAM. One-time options
   * (--fresh, --rtc, -c, scripts) are not passed on. */
  char **args = calloc((size_t) saved_argc + 1, sizeof *args);
  int n = 0;
  args[n++] = saved_argv[0];
  for (int i = 1; i < saved_argc; i++) {
    const char *a = saved_argv[i];
    if (!strcmp(a, "--flash") || !strcmp(a, "--scale")) {
      if (i + 1 < saved_argc) {
        args[n++] = saved_argv[i];
        args[n++] = saved_argv[++i];
      }
    } else if (!strcmp(a, "--rtc") || !strcmp(a, "-c") || !strcmp(a, "--commands")) {
      i++;
    }
  }
  args[n] = NULL;
  SDL_Quit();
  fflush(stdout);
  execvp(args[0], args);
  perror("execvp");
  exit(1);
}
#endif

static void frame(void) {
  int running = handle_events();
#ifndef __EMSCRIPTEN__
  poll_stdin();
#endif

  uint32_t now = SDL_GetTicks();
  uint32_t real = now - last_ticks;
  last_ticks = now;
  if (real > MAX_FRAME_MS)
    real = MAX_FRAME_MS;
  sim_advance(real * (uint32_t) sim_timescale());

  render();
  if (now - last_title_ticks >= 250) {
    last_title_ticks = now;
    char title[320];
    snprintf(title, sizeof title, "860C sim - %s", sim_status_line());
    SDL_SetWindowTitle(window, title);
  }

  if (sim_reboot_requested()) {
    sim_shutdown();
#ifdef __EMSCRIPTEN__
    emscripten_cancel_main_loop();
    /* power on again: reload without one-time options (the ?c= commands) */
    emscripten_run_script("location.replace(location.pathname)");
#else
    restart_process();
#endif
    return;
  }
  if (!running || sim_quit_requested()) {
    sim_shutdown();
#ifdef __EMSCRIPTEN__
    emscripten_cancel_main_loop();
#else
    SDL_Quit();
    exit(0);
#endif
  }
}

static void usage(const char *prog) {
  fprintf(stderr,
          "usage: %s [options] [script ...]\n"
          "  --flash FILE   persistent flash image (default sim860c-flash.bin)\n"
          "  --fresh        erase the flash image first (first boot)\n"
          "  --rtc HH:MM    set the RTC time of day at boot\n"
          "  --scale N      window scale 1..6 (default 2)\n"
          "  -c TEXT        commands to queue at start\n"
          "Commands can also be typed on standard input; 'help' lists them.\n",
          prog);
}

int main(int argc, char **argv) {
  sim_config_t cfg = {"sim860c-flash.bin", 0, -1, 0};
#ifndef __EMSCRIPTEN__
  saved_argc = argc;
  saved_argv = argv;
#endif

#ifdef __EMSCRIPTEN__
  scale = 1; /* the page scales the canvas with CSS */
#endif
  const char *cmds[32];
  int ncmds = 0, files[32];
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (!strcmp(a, "--fresh")) {
      cfg.fresh = 1;
    } else if (!strcmp(a, "--flash") && i + 1 < argc) {
      cfg.flash_path = argv[++i];
    } else if (!strcmp(a, "--scale") && i + 1 < argc) {
      scale = atoi(argv[++i]);
      if (scale < 1 || scale > 6) {
        usage(argv[0]);
        return 2;
      }
    } else if (!strcmp(a, "--rtc") && i + 1 < argc) {
      int h, m;
      if (sscanf(argv[++i], "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59) {
        usage(argv[0]);
        return 2;
      }
      cfg.rtc_minutes = h * 60 + m;
    } else if ((!strcmp(a, "-c") || !strcmp(a, "--commands")) && i + 1 < argc && ncmds < 32) {
      files[ncmds] = 0;
      cmds[ncmds++] = argv[++i];
    } else if (a[0] != '-' && ncmds < 32) {
      files[ncmds] = 1;
      cmds[ncmds++] = a;
    } else {
      usage(argv[0]);
      return 2;
    }
  }

#ifdef __EMSCRIPTEN__
  SDL_SetHint(SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT, "#canvas");
#endif
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
    fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }
  window = SDL_CreateWindow("860C sim", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, VIEW_W * scale,
                            VIEW_H * scale, 0);
  view = SDL_CreateRGBSurfaceWithFormat(0, VIEW_W, VIEW_H, 32, SDL_PIXELFORMAT_ARGB8888);
  if (!window || !view) {
    fprintf(stderr, "SDL: %s\n", SDL_GetError());
    return 1;
  }

  sim_init(&cfg);
  for (int i = 0; i < ncmds; i++) {
    if (files[i]) {
      FILE *f = fopen(cmds[i], "rb");
      if (!f) {
        fprintf(stderr, "cannot read %s\n", cmds[i]);
        return 2;
      }
      char buf[65536];
      size_t n = fread(buf, 1, sizeof buf - 1, f);
      fclose(f);
      buf[n] = 0;
      if (sim_command(buf) != 0) {
        fprintf(stderr, "%s: %s\n", cmds[i], sim_last_error());
        return 2;
      }
    } else if (sim_command(cmds[i]) != 0) {
      fprintf(stderr, "-c: %s\n", sim_last_error());
      return 2;
    }
  }

  last_ticks = SDL_GetTicks();
#ifdef __EMSCRIPTEN__
  emscripten_set_main_loop(frame, 0, 1);
#else
  for (;;) {
    frame();
    SDL_Delay(15);
  }
#endif
  return 0;
}
