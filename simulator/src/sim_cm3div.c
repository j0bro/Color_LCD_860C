/*
 * 860C display UI simulator - integer division with the Cortex-M3 result.
 *
 * tools/cm3_div.py replaces the firmware's udiv/sdiv/urem/srem operations
 * with these functions. The Cortex-M3 UDIV/SDIV instructions return 0 for a
 * zero divisor (DIV_0_TRP is not set by the firmware) and wrap INT_MIN / -1;
 * GCC computes the remainder as a - (a / b) * b. x86 hosts raise SIGFPE and
 * WebAssembly traps in these cases, so without this the simulator would stop
 * where the display continues. 64-bit division uses the same rule.
 *
 * Released under the GPL License, Version 3
 */
#include <stdint.h>

uint32_t sim_cm3_udiv32(uint32_t a, uint32_t b) { return b ? a / b : 0; }
uint32_t sim_cm3_urem32(uint32_t a, uint32_t b) { return b ? a % b : a; }
int32_t sim_cm3_sdiv32(int32_t a, int32_t b) {
  if (b == 0) return 0;
  if (b == -1) return (int32_t) (0u - (uint32_t) a); /* INT_MIN / -1 wraps to INT_MIN */
  return a / b;
}
int32_t sim_cm3_srem32(int32_t a, int32_t b) {
  if (b == 0) return a;
  if (b == -1) return 0;
  return a % b;
}

uint64_t sim_cm3_udiv64(uint64_t a, uint64_t b) { return b ? a / b : 0; }
uint64_t sim_cm3_urem64(uint64_t a, uint64_t b) { return b ? a % b : a; }
int64_t sim_cm3_sdiv64(int64_t a, int64_t b) {
  if (b == 0) return 0;
  if (b == -1) return (int64_t) (0u - (uint64_t) a);
  return a / b;
}
int64_t sim_cm3_srem64(int64_t a, int64_t b) {
  if (b == 0) return a;
  if (b == -1) return 0;
  return a % b;
}
