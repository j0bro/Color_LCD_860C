/*
 * 860C display UI simulator - persistence backend and host services.
 * Native/headless: a file (--flash). Web: browser local storage (base64).
 *
 * Released under the GPL License, Version 3
 */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "sim_internal.h"

/* Do not call time(): the firmware defines its own global void time(void)
 * (mainscreen.c), which the linker would use instead of the C library one. */

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <emscripten/html5.h>

int64_t sim_host_epoch_seconds(void) { return (int64_t) (emscripten_date_now() / 1000.0); }

EM_JS(int, web_storage_load, (uint8_t *buf, int len), {
  try {
    var s = window.localStorage.getItem("sim860c.flash");
    if (!s) return 0;
    var bin = atob(s);
    var n = Math.min(bin.length, len);
    for (var i = 0; i < n; i++) HEAPU8[buf + i] = bin.charCodeAt(i);
    return n;
  } catch (e) {
    console.warn("sim860c: local storage not available", e);
    return 0;
  }
});

EM_JS(void, web_storage_save, (const uint8_t *buf, int len), {
  try {
    var s = "";
    for (var i = 0; i < len; i++) s += String.fromCharCode(HEAPU8[buf + i]);
    window.localStorage.setItem("sim860c.flash", btoa(s));
  } catch (e) {
    console.warn("sim860c: cannot save to local storage", e);
  }
});

EM_JS(void, web_download_file, (const char *path), {
  var p = UTF8ToString(path);
  var data = FS.readFile(p);
  var blob = new Blob([data], {type: "image/png"});
  var a = document.createElement("a");
  a.href = URL.createObjectURL(blob);
  a.download = p.split("/").pop();
  document.body.appendChild(a);
  a.click();
  setTimeout(function() { URL.revokeObjectURL(a.href); a.remove(); }, 1000);
});

int sim_persist_load(uint8_t *buf, size_t len) { return web_storage_load(buf, (int) len); }
void sim_persist_save(const uint8_t *buf, size_t len) { web_storage_save(buf, (int) len); }
void sim_platform_after_screenshot(const char *path) { web_download_file(path); }

#else

int64_t sim_host_epoch_seconds(void) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  return (int64_t) ts.tv_sec;
}

int sim_persist_load(uint8_t *buf, size_t len) {
  if (!sim_cfg.flash_path)
    return 0;
  FILE *f = fopen(sim_cfg.flash_path, "rb");
  if (!f)
    return 0;
  size_t n = fread(buf, 1, len, f);
  fclose(f);
  return (int) n;
}

void sim_persist_save(const uint8_t *buf, size_t len) {
  if (!sim_cfg.flash_path)
    return;
  char tmp[1024];
  snprintf(tmp, sizeof tmp, "%s.tmp", sim_cfg.flash_path);
  FILE *f = fopen(tmp, "wb");
  if (!f) {
    sim_log("warning: cannot write %s", tmp);
    return;
  }
  size_t n = fwrite(buf, 1, len, f);
  if (fclose(f) != 0 || n != len || rename(tmp, sim_cfg.flash_path) != 0)
    sim_log("warning: cannot save flash image to %s", sim_cfg.flash_path);
}

void sim_platform_after_screenshot(const char *path) { (void) path; }

#endif
