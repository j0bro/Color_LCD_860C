/*
 * Prints sizeof(eeprom_data_t) with the simulator compiler flags, or, with
 * -DEXPECTED_EEPROM_SIZE=n, fails to compile if the size differs (used with
 * the ARM compiler by "make layout-check").
 */
#include "eeprom.h"

#ifdef EXPECTED_EEPROM_SIZE
_Static_assert(sizeof(eeprom_data_t) == EXPECTED_EEPROM_SIZE, "eeprom_data_t size differs from the simulator build");
#else
#include <stdio.h>

int main(void) {
  printf("%u\n", (unsigned) sizeof(eeprom_data_t));
  return 0;
}
#endif
