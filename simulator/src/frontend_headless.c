/*
 * 860C display UI simulator - headless front end.
 *
 * Runs command scripts against the simulator core in virtual time, for
 * automated checks and screenshots. Exit status: 0 = all commands passed,
 * 1 = a command failed (expect, screenshot, ...), 2 = usage or parse error.
 *
 * Released under the GPL License, Version 3
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sim_api.h"

static void usage(const char *prog) {
  fprintf(stderr,
          "usage: %s [options] [script ...]\n"
          "  -c, --commands TEXT  commands to run (';' or newline separated)\n"
          "  --flash FILE         persistent flash image (default: none, nothing is saved)\n"
          "  --fresh              erase the flash image first (first boot)\n"
          "  --rtc HH:MM          set the RTC time of day at boot\n"
          "  -h, --help           show this help\n"
          "Scripts and -c text run in the given order. Use 'help' for the command list.\n",
          prog);
}

static char *read_file(const char *path) {
  FILE *f = strcmp(path, "-") ? fopen(path, "rb") : stdin;
  if (!f)
    return NULL;
  size_t cap = 4096, len = 0;
  char *buf = malloc(cap);
  size_t n;
  while (buf && (n = fread(buf + len, 1, cap - len - 1, f)) > 0) {
    len += n;
    if (cap - len < 2) {
      char *nb = realloc(buf, cap * 2);
      if (!nb) {
        free(buf);
        buf = NULL;
        break;
      }
      buf = nb;
      cap *= 2;
    }
  }
  if (f != stdin)
    fclose(f);
  if (buf)
    buf[len] = 0;
  return buf;
}

static int parse_rtc(const char *s) {
  int h, m;
  char extra;
  if (sscanf(s, "%d:%d%c", &h, &m, &extra) != 2 || h < 0 || h > 23 || m < 0 || m > 59)
    return -1;
  return h * 60 + m;
}

int main(int argc, char **argv) {
  sim_config_t cfg = {NULL, 0, -1, 1};
  const char *sources[64];
  int is_text[64];
  int nsources = 0;

  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
      usage(argv[0]);
      return 0;
    } else if (!strcmp(a, "--fresh")) {
      cfg.fresh = 1;
    } else if ((!strcmp(a, "--flash") || !strcmp(a, "--rtc") || !strcmp(a, "-c") || !strcmp(a, "--commands")) &&
               i + 1 < argc) {
      const char *v = argv[++i];
      if (!strcmp(a, "--flash")) {
        cfg.flash_path = v;
      } else if (!strcmp(a, "--rtc")) {
        cfg.rtc_minutes = parse_rtc(v);
        if (cfg.rtc_minutes < 0) {
          fprintf(stderr, "--rtc: expected HH:MM\n");
          return 2;
        }
      } else if (nsources < 64) {
        is_text[nsources] = 1;
        sources[nsources++] = v;
      }
    } else if (a[0] == '-' && a[1] != 0) {
      usage(argv[0]);
      return 2;
    } else if (nsources < 64) {
      is_text[nsources] = 0;
      sources[nsources++] = a;
    }
  }

  /* Parse every script before the simulation starts, so a typo fails fast. */
  sim_init(&cfg);
  for (int i = 0; i < nsources; i++) {
    char *text = is_text[i] ? strdup(sources[i]) : read_file(sources[i]);
    if (!text) {
      fprintf(stderr, "cannot read %s\n", sources[i]);
      sim_shutdown();
      return 2;
    }
    int rc = sim_command(text);
    free(text);
    if (rc != 0) {
      fprintf(stderr, "%s: %s\n", is_text[i] ? "-c" : sources[i], sim_last_error());
      sim_shutdown();
      return 2;
    }
  }

  while (sim_queue_pending() && !sim_quit_requested())
    sim_advance(1);

  sim_shutdown();
  int failures = sim_command_failures();
  if (failures)
    printf("%d command(s) failed\n", failures);
  return failures ? 1 : 0;
}
