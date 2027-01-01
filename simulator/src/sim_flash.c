/*
 * 860C display UI simulator - flash EEPROM emulation and persistent storage.
 *
 * Replaces firmware/860C_850C/src/eeprom-hw.c. The two-page algorithm (magic
 * key, write ID, page rotation) is the same; the flash is a half-word array
 * with STM32F1 flash rules instead of the memory at 0x0807F000.
 *
 * Persistent blob = 4096-byte flash image (page 0 then page 1, half-words
 * little-endian) + 32-byte backup-domain trailer (RTC).
 *
 * Released under the GPL License, Version 3
 */
#include <stdio.h>
#include <string.h>

#include "sim_internal.h"

#include "eeprom.h"
#include "eeprom_hw.h"

#define EEPROM_PAGE_KEY_ADDRESS (1024 - 1)
#define EEPROM_PAGE_WRITE_ID_ADDRESS (EEPROM_PAGE_KEY_ADDRESS - 1)
#define EEPROM_MAGIC_KEY ((uint8_t) 0x5a)

#define BKP_CONFIGURATION_DONE 0xAAAA
#define TRAILER_MAGIC "860CBKP1"
#define TRAILER_BYTES 32
#define BLOB_BYTES (SIM_FLASH_BYTES + TRAILER_BYTES)

/* The EEPROM data plus key must fit in one page below the write-ID and key. */
_Static_assert(1 + sizeof(eeprom_data_t) <= EEPROM_PAGE_WRITE_ID_ADDRESS,
               "eeprom_data_t does not fit in one flash page");

static uint16_t flash[2 * SIM_FLASH_PAGE_HALFWORDS];
static uint32_t ui32_m_eeprom_page = 0;
static int dirty;

/* ---------------- flash rules ---------------- */

static void flash_erase_page(uint32_t page) {
  for (int i = 0; i < SIM_FLASH_PAGE_HALFWORDS; i++)
    flash[page * SIM_FLASH_PAGE_HALFWORDS + i] = 0xFFFF;
  dirty = 1;
}

/* FLASH_ProgramHalfWord(): only erased half-words can be programmed (writing 0 is allowed). */
static int flash_program_halfword(uint32_t index, uint16_t value) {
  if (index >= 2 * SIM_FLASH_PAGE_HALFWORDS) {
    sim_log("warning: EEPROM write outside the emulated flash (half-word %u)", (unsigned) index);
    return 1;
  }
  if (flash[index] != 0xFFFF && value != 0) {
    sim_log("warning: flash program error (PGERR) at half-word %u: 0x%04x -> 0x%04x", (unsigned) index,
            flash[index], value);
    return 1;
  }
  flash[index] = value;
  dirty = 1;
  return 0;
}

static uint8_t eeprom_read_from_page(uint32_t ui32_address, uint32_t ui32_eeprom_page) {
  uint32_t index = ui32_eeprom_page * SIM_FLASH_PAGE_HALFWORDS + ui32_address;
  if (index >= 2 * SIM_FLASH_PAGE_HALFWORDS) {
    sim_log("warning: EEPROM read outside the emulated flash (half-word %u)", (unsigned) index);
    return 0xFF;
  }
  return (uint8_t) flash[index];
}

static uint8_t eeprom_read(uint32_t ui32_address) { return eeprom_read_from_page(ui32_address, ui32_m_eeprom_page); }

/* ---------------- eeprom-hw.c API ---------------- */

void eeprom_hw_init(void) {}

uint32_t eeprom_write(uint32_t ui32_address, uint8_t ui8_data) {
  return (uint32_t) flash_program_halfword(ui32_m_eeprom_page * SIM_FLASH_PAGE_HALFWORDS + ui32_address, ui8_data);
}

static void find_valid_page(void) {
  if ((eeprom_read_from_page(EEPROM_PAGE_KEY_ADDRESS, 0) != EEPROM_MAGIC_KEY) &&
      (eeprom_read_from_page(EEPROM_PAGE_KEY_ADDRESS, 1) != EEPROM_MAGIC_KEY)) {
    ui32_m_eeprom_page = 0;
    flash_erase_page(ui32_m_eeprom_page);
    eeprom_write(EEPROM_PAGE_KEY_ADDRESS, EEPROM_MAGIC_KEY);
    eeprom_write(EEPROM_PAGE_WRITE_ID_ADDRESS, 1);
  } else if ((eeprom_read_from_page(EEPROM_PAGE_KEY_ADDRESS, 0) == EEPROM_MAGIC_KEY) &&
             (eeprom_read_from_page(EEPROM_PAGE_KEY_ADDRESS, 1) == EEPROM_MAGIC_KEY)) {
    if (eeprom_read_from_page(EEPROM_PAGE_WRITE_ID_ADDRESS, 1) > eeprom_read_from_page(EEPROM_PAGE_WRITE_ID_ADDRESS, 0))
      ui32_m_eeprom_page = 1;
    else
      ui32_m_eeprom_page = 0;
  } else if (eeprom_read_from_page(EEPROM_PAGE_KEY_ADDRESS, 0) == EEPROM_MAGIC_KEY) {
    ui32_m_eeprom_page = 0;
  } else {
    ui32_m_eeprom_page = 1;
  }
}

bool flash_read_words(void *dest, uint16_t length_words) {
  find_valid_page();

  if (eeprom_read(ADDRESS_KEY) != KEY)
    return false;

  for (unsigned i = 0; i < sizeof(uint32_t) * length_words; i++)
    ((uint8_t *) dest)[i] = eeprom_read(1 + i);

  return true;
}

bool flash_write_words(const void *value, uint16_t length_words) {
  ui32_m_eeprom_page = (ui32_m_eeprom_page + 1) % 2;

  flash_erase_page(ui32_m_eeprom_page);
  const uint8_t *p = value;
  for (uint32_t i = 0; i < sizeof(uint32_t) * length_words; i++)
    eeprom_write(1 + i, p[i]);
  eeprom_write(ADDRESS_KEY, KEY);
  eeprom_write(EEPROM_PAGE_KEY_ADDRESS, EEPROM_MAGIC_KEY);
  uint8_t write_id = eeprom_read_from_page(EEPROM_PAGE_WRITE_ID_ADDRESS, (ui32_m_eeprom_page == 0) ? 1 : 0) + 1;
  eeprom_write(EEPROM_PAGE_WRITE_ID_ADDRESS, write_id);

  sim_flash_save();
  return true;
}

/* ---------------- persistent blob ---------------- */

static void put_u32(uint8_t *p, uint32_t v) {
  for (int i = 0; i < 4; i++)
    p[i] = (uint8_t) (v >> (8 * i));
}

static uint32_t get_u32(const uint8_t *p) {
  return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

void sim_flash_boot(void) {
  static uint8_t blob[BLOB_BYTES];
  int configured = 0;
  uint32_t counter = 0;

  for (int i = 0; i < 2 * SIM_FLASH_PAGE_HALFWORDS; i++)
    flash[i] = 0xFFFF;
  ui32_m_eeprom_page = 0;

  int n = sim_cfg.fresh ? 0 : sim_persist_load(blob, sizeof blob);
  if (n >= SIM_FLASH_BYTES) {
    for (int i = 0; i < 2 * SIM_FLASH_PAGE_HALFWORDS; i++)
      flash[i] = (uint16_t) (blob[2 * i] | (blob[2 * i + 1] << 8));
    if (n == BLOB_BYTES && memcmp(blob + SIM_FLASH_BYTES, TRAILER_MAGIC, 8) == 0) {
      const uint8_t *t = blob + SIM_FLASH_BYTES;
      configured = get_u32(t + 8) == BKP_CONFIGURATION_DONE;
      counter = get_u32(t + 12);
      int64_t saved_epoch = (int64_t) get_u32(t + 16) | ((int64_t) get_u32(t + 20) << 32);
      int64_t now = sim_host_epoch_seconds();
      if (configured && now > saved_epoch)
        counter += (uint32_t) (now - saved_epoch); /* the RTC kept running while off */
    }
    sim_log("flash image loaded (%d bytes)", n);
  } else if (n > 0) {
    sim_log("warning: stored flash image too short (%d bytes), starting as a new display", n);
  } else {
    sim_log("no stored flash image: first boot");
  }

  if (sim_cfg.rtc_minutes >= 0) {
    configured = 1;
    counter = (uint32_t) sim_cfg.rtc_minutes * 60;
  }
  sim_rtc_boot(counter, configured);
  dirty = sim_cfg.fresh;
}

void sim_flash_save(void) {
  static uint8_t blob[BLOB_BYTES];
  for (int i = 0; i < 2 * SIM_FLASH_PAGE_HALFWORDS; i++) {
    blob[2 * i] = (uint8_t) flash[i];
    blob[2 * i + 1] = (uint8_t) (flash[i] >> 8);
  }
  uint8_t *t = blob + SIM_FLASH_BYTES;
  memset(t, 0, TRAILER_BYTES);
  memcpy(t, TRAILER_MAGIC, 8);
  put_u32(t + 8, sim_rtc_configured() ? BKP_CONFIGURATION_DONE : 0);
  put_u32(t + 12, sim_rtc_counter());
  int64_t now = sim_host_epoch_seconds();
  put_u32(t + 16, (uint32_t) now);
  put_u32(t + 20, (uint32_t) ((uint64_t) now >> 32));
  sim_persist_save(blob, sizeof blob);
  dirty = 0;
}

void sim_flash_flush_if_dirty(void) {
  if (dirty)
    sim_flash_save();
}

void sim_flash_erase_storage(void) {
  for (int i = 0; i < 2 * SIM_FLASH_PAGE_HALFWORDS; i++)
    flash[i] = 0xFFFF;
  ui32_m_eeprom_page = 0;
  sim_rtc_boot(0, 0);
  sim_flash_save();
  sim_log("flash image and RTC backup domain erased (next boot is a first boot)");
}
