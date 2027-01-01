/*
 * 860C display UI simulator - command language and queue.
 *
 * The same commands drive headless scripts, the native standard input and the
 * web page controls. Commands are validated when queued and executed between
 * 1 ms steps; "wait" blocks the queue for virtual time.
 *
 * Released under the GPL License, Version 3
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "sim_internal.h"

#include "screen.h"
#include "mainscreen.h"
#include "configscreen.h"
#include "state.h"

#define QUEUE_SIZE 4096
#define LINE_MAX_LEN 256

typedef struct {
  char text[LINE_MAX_LEN];
  int line;
} entry_t;

static entry_t queue[QUEUE_SIZE];
static int q_head, q_count;
static uint32_t wait_until;
static int waiting;
static char last_error[LINE_MAX_LEN + 64];
static int failures;

static const char *button_names[SIM_BUTTON_COUNT] = {"onoff", "up", "down", "m"};

static const char *help_text =
    "commands (one per line or separated by ';', '#' starts a comment):\n"
    "  wait <ms>                      pause the queue for virtual time\n"
    "  press <button> [ms]            hold a button for ms (default 150), then release\n"
    "  hold <button> | release <button>   buttons: onoff (power), up, down, m\n"
    "  speed <km/h>                   wheel speed (relative: +1 / -1)\n"
    "  cadence <rpm>                  pedal cadence\n"
    "  torque <adc-steps>             pedal torque delta (0..1023)\n"
    "  voltage <V>                    battery voltage\n"
    "  current <A>                    battery current\n"
    "  motor-current <A>|auto         motor current (auto = battery current)\n"
    "  temperature <C>                motor temperature (alias: temp)\n"
    "  throttle <0..255>              throttle value\n"
    "  brake on|off|toggle            brake signal\n"
    "  error none|e02..e08|undervoltage|next   inject a motor error\n"
    "  link on|off|toggle             UART link to the motor\n"
    "  motor-version <a.b.c>          firmware version reported by the motor\n"
    "  motor-restart                  power-cycle the simulated motor\n"
    "  light <0..4095>|dark|bright|toggle   light sensor ADC (dark 4090, bright 1150)\n"
    "  timescale <1..100>|next        interactive speed factor\n"
    "  screenshot <file.png>          write the frame buffer as PNG\n"
    "  eeprom-reset                   erase flash image and RTC, reboot as a new display\n"
    "  expect <key> [op] <value>      check state (keys: powered, motor, screen, ui.<field>)\n"
    "  status                         print the status line\n"
    "  trace on|off                   print UART frames\n"
    "  help | quit\n";

const char *sim_last_error(void) { return last_error; }
int sim_queue_pending(void) { return q_count + waiting; }
int sim_command_failures(void) { return failures; }

const char *sim_motor_state_name(int state) {
  switch (state) {
    case MOTOR_INIT_GET_MOTOR_ALIVE: return "GET_MOTOR_ALIVE";
    case MOTOR_INIT_WAIT_MOTOR_ALIVE: return "WAIT_MOTOR_ALIVE";
    case MOTOR_INIT_GET_MOTOR_FIRMWARE_VERSION: return "GET_MOTOR_FIRMWARE_VERSION";
    case MOTOR_INIT_WAIT_MOTOR_FIRMWARE_VERSION: return "WAIT_MOTOR_FIRMWARE_VERSION";
    case MOTOR_INIT_GOT_MOTOR_FIRMWARE_VERSION: return "GOT_MOTOR_FIRMWARE_VERSION";
    case MOTOR_INIT_ERROR_GET_FIRMWARE_VERSION: return "ERROR_GET_FIRMWARE_VERSION";
    case MOTOR_INIT_RECEIVED_MOTOR_FIRMWARE_VERSION: return "RECEIVED_MOTOR_FIRMWARE_VERSION";
    case MOTOR_INIT_ERROR_FIRMWARE_VERSION: return "ERROR_FIRMWARE_VERSION";
    case MOTOR_INIT_SET_CONFIGURATIONS: return "SET_CONFIGURATIONS";
    case MOTOR_INIT_WAIT_CONFIGURATIONS_OK: return "WAIT_CONFIGURATIONS_OK";
    case MOTOR_INIT_WAIT_GOT_CONFIGURATIONS_OK: return "WAIT_GOT_CONFIGURATIONS_OK";
    case MOTOR_INIT_ERROR_SET_CONFIGURATIONS: return "ERROR_SET_CONFIGURATIONS";
    case MOTOR_INIT_ERROR: return "ERROR";
    case MOTOR_INIT_READY: return "READY";
    case MOTOR_INIT_SIMULATING: return "SIMULATING";
    default: return "UNKNOWN";
  }
}

extern Screen mainScreen3; /* defined in mainscreen-850.c, not in a header */

const char *sim_screen_name(void) {
  Screen *s = getCurrentScreen();
  if (!sim_powered) return "off";
  if (s == &bootScreen) return "boot";
  if (s == &mainScreen1) return "main1";
  if (s == &mainScreen2) return "main2";
  if (s == &mainScreen3) return "main3";
  if (s == &configScreen) return "config";
  return s ? "other" : "none";
}

/* ---------------- parsing helpers ---------------- */

static int fail(const char *fmt, const char *arg) {
  snprintf(last_error, sizeof last_error, fmt, arg ? arg : "");
  return -1;
}

static int parse_button(const char *s) {
  if (!s) return -1;
  if (!strcmp(s, "power") || !strcmp(s, "pwr") || !strcmp(s, "onoff") || !strcmp(s, "on/off")) return SIM_BUTTON_ONOFF;
  for (int i = 0; i < SIM_BUTTON_COUNT; i++)
    if (!strcmp(s, button_names[i])) return i;
  return -1;
}

/* Parses "12.3", "+1", "-0.5" into a value scaled by `scale` (1 or 10).
 * *relative is set when the text starts with a sign. */
static int parse_number(const char *s, int scale, int *out, int *relative) {
  if (!s || !*s) return -1;
  char *end;
  double v = strtod(s, &end);
  if (*end) return -1;
  *relative = (s[0] == '+' || s[0] == '-');
  *out = (int) (v * scale + (v >= 0 ? 0.5 : -0.5));
  return 0;
}

static int set_value(const char *name, const char *arg, int scale, int lo, int hi, int *field, int exec) {
  int v, rel;
  if (parse_number(arg, scale, &v, &rel) != 0)
    return fail("%s: expected a number", name);
  if (rel) {
    if (exec) {
      v += *field;
      *field = v < lo ? lo : (v > hi ? hi : v);
    }
    return 0;
  }
  if (v < lo || v > hi)
    return fail("%s: value out of range", name);
  if (exec)
    *field = v;
  return 0;
}

static int parse_onoff(const char *s, int current, int *out) {
  if (!s) return -1;
  if (!strcmp(s, "on") || !strcmp(s, "1") || !strcmp(s, "yes")) *out = 1;
  else if (!strcmp(s, "off") || !strcmp(s, "0") || !strcmp(s, "no")) *out = 0;
  else if (!strcmp(s, "toggle")) *out = !current;
  else return -1;
  return 0;
}

static int compare(long a, const char *op, long b) {
  if (!strcmp(op, "=") || !strcmp(op, "==")) return a == b;
  if (!strcmp(op, "!=")) return a != b;
  if (!strcmp(op, ">")) return a > b;
  if (!strcmp(op, "<")) return a < b;
  if (!strcmp(op, ">=")) return a >= b;
  if (!strcmp(op, "<=")) return a <= b;
  return -1;
}

static int ui_field(const char *name, long *out) {
  struct { const char *n; long v; } f[] = {
      {"wheel_speed_x10", ui_vars.ui16_wheel_speed_x10},
      {"battery_voltage_x10", ui_vars.ui16_battery_voltage_filtered_x10},
      {"battery_current_x5", ui_vars.ui16_battery_current_filtered_x5},
      {"error_states", ui_vars.ui8_error_states},
      {"assist_level", ui_vars.ui8_assist_level},
      {"odometer_x10", (long) ui_vars.ui32_odometer_x10},
      {"trip_a_distance_x10", (long) ui_vars.ui32_trip_a_distance_x10},
      {"motor_temperature", ui_vars.ui8_motor_temperature},
      {"pedal_cadence", ui_vars.ui8_pedal_cadence_filtered},
      {"lights", ui_vars.ui8_lights},
      {"riding_mode", ui_vars.ui8_riding_mode},
      {"street_mode", ui_vars.ui8_street_mode_enabled},
      {"wheel_perimeter", ui_vars.ui16_wheel_perimeter},
  };
  for (unsigned i = 0; i < sizeof f / sizeof f[0]; i++)
    if (!strcmp(name, f[i].n)) {
      *out = f[i].v;
      return 0;
    }
  return -1;
}

static int do_expect(char **argv, int argc, int exec, int line) {
  if (argc < 3 || argc > 4)
    return fail("expect: usage: expect <key> [op] <value>%s", NULL);
  const char *key = argv[1];
  const char *op = argc == 4 ? argv[2] : "=";
  const char *want = argv[argc - 1];
  if (compare(0, op, 0) < 0)
    return fail("expect: unknown operator '%s'", op);

  if (!strcmp(key, "motor") || !strcmp(key, "screen")) {
    if (strcmp(op, "=") && strcmp(op, "==") && strcmp(op, "!="))
      return fail("expect: only = and != for '%s'", key);
    if (!exec) return 0;
    const char *have = !strcmp(key, "motor") ? sim_motor_state_name(g_motor_init_state) : sim_screen_name();
    int eq = !strcmp(have, want);
    if (eq == (op[0] == '!')) {
      failures++;
      printf("line %d: expect %s %s %s failed: value is %s\n", line, key, op, want, have);
      fflush(stdout);
    }
    return 0;
  }

  long have;
  if (!strcmp(key, "powered")) {
    have = sim_powered;
  } else if (!strncmp(key, "ui.", 3)) {
    if (ui_field(key + 3, &have) != 0)
      return fail("expect: unknown field '%s'", key);
  } else {
    return fail("expect: unknown key '%s' (powered, motor, screen, ui.<field>)", key);
  }
  char *end;
  long w = strtol(want, &end, 10);
  if (*end)
    return fail("expect: '%s' is not an integer", want);
  if (!exec) return 0;
  if (!compare(have, op, w)) {
    failures++;
    printf("line %d: expect %s %s %ld failed: value is %ld\n", line, key, op, w, have);
    fflush(stdout);
  }
  return 0;
}

/* Validates (exec = 0) or executes (exec = 1) one command line. */
static int run_line(const char *text, int exec, int line) {
  char buf[LINE_MAX_LEN];
  char *argv[8];
  int argc = 0;

  snprintf(buf, sizeof buf, "%s", text);
  for (char *p = strtok(buf, " \t\r"); p && argc < 8; p = strtok(NULL, " \t\r"))
    argv[argc++] = p;
  if (argc == 0)
    return 0;
  for (char *p = argv[0]; *p; p++)
    *p = (char) tolower((unsigned char) *p);
  const char *cmd = argv[0];
  const char *a1 = argc > 1 ? argv[1] : NULL;

  if (!strcmp(cmd, "help")) {
    if (exec) { fputs(help_text, stdout); fflush(stdout); }
    return 0;
  }
  if (!strcmp(cmd, "wait")) {
    int ms, rel;
    if (parse_number(a1, 1, &ms, &rel) != 0 || ms < 0)
      return fail("wait: expected milliseconds%s", NULL);
    if (exec) {
      wait_until = sim_ms + (uint32_t) ms;
      waiting = ms > 0;
    }
    return 0;
  }
  if (!strcmp(cmd, "press")) {
    int ms, rel;
    if (parse_button(a1) < 0) return fail("press: button must be onoff, up, down or m%s", NULL);
    if (argc > 2 && (parse_number(argv[2], 1, &ms, &rel) != 0 || rel || ms < 1))
      return fail("press: duration must be a positive number of ms%s", NULL);
    return 0; /* expanded to hold / wait / release when queued */
  }
  if (!strcmp(cmd, "hold") || !strcmp(cmd, "release")) {
    int b = parse_button(a1);
    if (b < 0) return fail("%s: button must be onoff, up, down or m", cmd);
    if (exec) sim_button(b, SIM_SOURCE_COMMAND, cmd[0] == 'h');
    return 0;
  }
  if (!strcmp(cmd, "speed")) return set_value(cmd, a1, 10, 0, 2047, &sim_motor_in.speed_x10, exec);
  if (!strcmp(cmd, "cadence")) return set_value(cmd, a1, 1, 0, 255, &sim_motor_in.cadence_rpm, exec);
  if (!strcmp(cmd, "torque")) return set_value(cmd, a1, 1, 0, 1023, &sim_motor_in.torque_delta, exec);
  if (!strcmp(cmd, "voltage")) return set_value(cmd, a1, 10, 0, 885, &sim_motor_in.voltage_x10, exec);
  if (!strcmp(cmd, "current")) return set_value(cmd, a1, 10, 0, 510, &sim_motor_in.current_x10, exec);
  if (!strcmp(cmd, "motor-current")) {
    if (a1 && !strcmp(a1, "auto")) {
      if (exec) sim_motor_in.motor_current_x10 = -1;
      return 0;
    }
    if (sim_motor_in.motor_current_x10 < 0 && a1 && (a1[0] == '+' || a1[0] == '-') && exec)
      sim_motor_in.motor_current_x10 = sim_motor_in.current_x10;
    return set_value(cmd, a1, 10, 0, 510, &sim_motor_in.motor_current_x10, exec);
  }
  if (!strcmp(cmd, "temperature") || !strcmp(cmd, "temp"))
    return set_value("temperature", a1, 1, 0, 255, &sim_motor_in.temperature_c, exec);
  if (!strcmp(cmd, "throttle")) return set_value(cmd, a1, 1, 0, 255, &sim_motor_in.throttle, exec);
  if (!strcmp(cmd, "brake") || !strcmp(cmd, "link") || !strcmp(cmd, "trace")) {
    int *field = cmd[0] == 'b' ? &sim_motor_in.brake : cmd[0] == 'l' ? &sim_motor_in.link : &sim_trace_uart;
    int v;
    if (parse_onoff(a1, *field, &v) != 0) return fail("%s: expected on, off or toggle", cmd);
    if (exec) {
      *field = v;
      if (cmd[0] == 'l') sim_log("motor link %s", v ? "on" : "off");
    }
    return 0;
  }
  if (!strcmp(cmd, "error")) {
    int bits = -1, uv = 0;
    if (!a1) return fail("error: expected none, e02..e08, undervoltage or next%s", NULL);
    if (!strcmp(a1, "none") || !strcmp(a1, "clear")) bits = 0;
    else if (!strcmp(a1, "undervoltage") || !strcmp(a1, "e09") || !strcmp(a1, "e9")) { bits = 0; uv = 1; }
    else if (!strcmp(a1, "next")) {
      /* none -> e02 .. e08 -> undervoltage -> none */
      int cur = sim_motor_in.undervoltage ? 9 : 0;
      for (int b = 1; b <= 7 && !cur; b++)
        if (sim_motor_in.error_bits & (1 << b)) cur = b + 1;
      int next = cur == 0 ? 2 : cur + 1;
      if (next == 10) bits = 0;
      else if (next == 9) { bits = 0; uv = 1; }
      else bits = 1 << (next - 1);
    } else if ((a1[0] == 'e' || a1[0] == 'E') && strlen(a1) >= 2) {
      int n = atoi(a1 + 1);
      if (n >= 2 && n <= 8) bits = 1 << (n - 1);
    }
    if (bits < 0) return fail("error: unknown error '%s'", a1);
    if (exec) {
      sim_motor_in.error_bits = bits;
      sim_motor_in.undervoltage = uv;
      sim_log("motor error injection: %s", uv ? "undervoltage" : bits ? a1 : "none");
    }
    return 0;
  }
  if (!strcmp(cmd, "motor-version")) {
    int a, b, c;
    char extra;
    if (!a1 || sscanf(a1, "%d.%d.%d%c", &a, &b, &c, &extra) != 3 || a < 0 || a > 255 || b < 0 || b > 255 || c < 0 ||
        c > 255)
      return fail("motor-version: expected major.minor.patch%s", NULL);
    if (exec) {
      sim_motor_in.version[0] = a;
      sim_motor_in.version[1] = b;
      sim_motor_in.version[2] = c;
    }
    return 0;
  }
  if (!strcmp(cmd, "motor-restart")) {
    if (exec) {
      sim_motor_power_on();
      sim_log("motor restarted");
    }
    return 0;
  }
  if (!strcmp(cmd, "light")) {
    int v, rel;
    int cur = sim_light_sensor_adc;
    if (a1 && !strcmp(a1, "dark")) v = 4090;
    else if (a1 && !strcmp(a1, "bright")) v = 1150;
    else if (a1 && !strcmp(a1, "toggle")) v = cur > 2600 ? 1150 : 4090;
    else if (parse_number(a1, 1, &v, &rel) != 0 || v < 0 || v > 4095 || rel)
      return fail("light: expected 0..4095, dark, bright or toggle%s", NULL);
    if (exec) sim_light_sensor_adc = (uint16_t) v;
    return 0;
  }
  if (!strcmp(cmd, "timescale")) {
    int v, rel;
    if (a1 && !strcmp(a1, "next")) {
      if (exec) {
        int t = sim_timescale();
        sim_set_timescale(t == 1 ? 10 : t == 10 ? 60 : 1);
        sim_log("timescale x%d", sim_timescale());
      }
      return 0;
    }
    if (parse_number(a1, 1, &v, &rel) != 0 || rel || v < 1 || v > 100)
      return fail("timescale: expected 1..100 or next%s", NULL);
    if (exec) sim_set_timescale(v);
    return 0;
  }
  if (!strcmp(cmd, "screenshot")) {
    if (!a1) return fail("screenshot: expected a file name%s", NULL);
    if (exec) {
      if (sim_png_write_rgb565(a1, &sim_fb[0][0], SIM_LCD_WIDTH, SIM_LCD_HEIGHT) != 0) {
        failures++;
        sim_log("line %d: cannot write screenshot %s", line, a1);
      } else {
        sim_log("screenshot written: %s", a1);
        sim_platform_after_screenshot(a1);
      }
    }
    return 0;
  }
  if (!strcmp(cmd, "eeprom-reset")) {
    if (exec) {
      sim_powered = 0; /* stop the firmware without its power-off EEPROM write */
      sim_flash_erase_storage();
      if (!sim_cfg.headless)
        sim_request_reboot();
      else
        sim_log("display stopped; a new headless run is the first boot");
    }
    return 0;
  }
  if (!strcmp(cmd, "expect")) return do_expect(argv, argc, exec, line);
  if (!strcmp(cmd, "status")) {
    if (exec) sim_log("%s", sim_status_line());
    return 0;
  }
  if (!strcmp(cmd, "quit") || !strcmp(cmd, "exit")) {
    if (exec) sim_request_quit();
    return 0;
  }
  return fail("unknown command '%s' (try help)", cmd);
}

static int push(const char *text, int line) {
  if (q_count >= QUEUE_SIZE)
    return fail("command queue full%s", NULL);
  entry_t *e = &queue[(q_head + q_count) % QUEUE_SIZE];
  snprintf(e->text, sizeof e->text, "%s", text);
  e->line = line;
  q_count++;
  return 0;
}

int sim_command(const char *text) {
  /* split into commands; validate all before queueing any */
  enum { MAX_CMDS = 2048 };
  static char cmds[MAX_CMDS][LINE_MAX_LEN];
  static int lines[MAX_CMDS];
  int n = 0, line = 1;
  const char *p = text;

  last_error[0] = 0;
  while (*p) {
    const char *end = p;
    while (*end && *end != '\n' && *end != ';') end++;
    int len = (int) (end - p);
    char tmp[LINE_MAX_LEN];
    if (len >= LINE_MAX_LEN) {
      snprintf(last_error, sizeof last_error, "line %d: command too long", line);
      return -1;
    }
    memcpy(tmp, p, len);
    tmp[len] = 0;
    char *hash = strchr(tmp, '#');
    if (hash) *hash = 0;
    char *s = tmp;
    while (isspace((unsigned char) *s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char) e[-1])) *--e = 0;
    if (*s) {
      if (n >= MAX_CMDS) {
        snprintf(last_error, sizeof last_error, "line %d: too many commands", line);
        return -1;
      }
      if (run_line(s, 0, line) != 0) {
        char msg[sizeof last_error];
        snprintf(msg, sizeof msg, "line %d: %s", line, last_error);
        snprintf(last_error, sizeof last_error, "%s", msg);
        return -1;
      }
      snprintf(cmds[n], LINE_MAX_LEN, "%s", s);
      lines[n++] = line;
    }
    if (*end == '\n') line++;
    p = *end ? end + 1 : end;
  }

  for (int i = 0; i < n; i++) {
    char word[16] = "", b[16] = "";
    int ms = 150;
    if (sscanf(cmds[i], "%15s %15s %d", word, b, &ms) >= 2 && !strcasecmp(word, "press")) {
      char tmp[64];
      if (parse_button(b) < 0) {
        snprintf(last_error, sizeof last_error, "line %d: press: button must be onoff, up, down or m", lines[i]);
        return -1;
      }
      snprintf(tmp, sizeof tmp, "hold %s", b);
      if (push(tmp, lines[i])) return -1;
      snprintf(tmp, sizeof tmp, "wait %d", ms);
      if (push(tmp, lines[i])) return -1;
      snprintf(tmp, sizeof tmp, "release %s", b);
      if (push(tmp, lines[i])) return -1;
    } else if (push(cmds[i], lines[i])) {
      return -1;
    }
  }
  return 0;
}

void sim_cmd_run_due(void) {
  if (waiting) {
    if ((int32_t) (sim_ms - wait_until) < 0)
      return;
    waiting = 0;
  }
  while (q_count > 0 && !waiting && !sim_quit_requested()) {
    entry_t *e = &queue[q_head];
    q_head = (q_head + 1) % QUEUE_SIZE;
    q_count--;
    if (run_line(e->text, 1, e->line) != 0) {
      failures++;
      printf("line %d: %s\n", e->line, last_error);
      fflush(stdout);
    }
    if (failures && sim_cfg.headless)
      sim_request_quit();
  }
}
