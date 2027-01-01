/*
 * 860C display UI simulator - minimal PNG writer (8-bit RGB, stored deflate
 * blocks), so screenshots need no zlib or libpng.
 *
 * Released under the GPL License, Version 3
 */
#include <stdio.h>
#include <stdlib.h>

#include "sim_internal.h"

static uint32_t crc_table[256];

static void crc_init(void) {
  for (uint32_t n = 0; n < 256; n++) {
    uint32_t c = n;
    for (int k = 0; k < 8; k++)
      c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    crc_table[n] = c;
  }
}

static uint32_t crc_update(uint32_t crc, const uint8_t *buf, size_t len) {
  for (size_t i = 0; i < len; i++)
    crc = crc_table[(crc ^ buf[i]) & 0xFF] ^ (crc >> 8);
  return crc;
}

static void be32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t) (v >> 24);
  p[1] = (uint8_t) (v >> 16);
  p[2] = (uint8_t) (v >> 8);
  p[3] = (uint8_t) v;
}

static int write_chunk(FILE *f, const char *type, const uint8_t *data, uint32_t len) {
  uint8_t hdr[8];
  be32(hdr, len);
  for (int i = 0; i < 4; i++)
    hdr[4 + i] = (uint8_t) type[i];
  uint32_t crc = crc_update(0xFFFFFFFFu, hdr + 4, 4);
  crc = crc_update(crc, data, len) ^ 0xFFFFFFFFu;
  uint8_t tail[4];
  be32(tail, crc);
  return fwrite(hdr, 1, 8, f) == 8 && (len == 0 || fwrite(data, 1, len, f) == len) && fwrite(tail, 1, 4, f) == 4 ? 0 : -1;
}

int sim_png_write_rgb565(const char *path, const uint16_t *pixels, int width, int height) {
  static int crc_ready;
  if (!crc_ready) {
    crc_init();
    crc_ready = 1;
  }

  size_t row = (size_t) width * 3 + 1; /* filter byte + RGB */
  size_t raw_len = row * (size_t) height;
  uint8_t *raw = malloc(raw_len);
  if (!raw)
    return -1;
  for (int y = 0; y < height; y++) {
    uint8_t *r = raw + row * y;
    r[0] = 0;
    for (int x = 0; x < width; x++) {
      uint16_t c = pixels[y * width + x];
      uint8_t r5 = (c >> 11) & 0x1F, g6 = (c >> 5) & 0x3F, b5 = c & 0x1F;
      r[1 + 3 * x] = (uint8_t) ((r5 << 3) | (r5 >> 2));
      r[2 + 3 * x] = (uint8_t) ((g6 << 2) | (g6 >> 4));
      r[3 + 3 * x] = (uint8_t) ((b5 << 3) | (b5 >> 2));
    }
  }

  /* zlib stream: header, stored blocks of at most 65535 bytes, Adler-32 */
  size_t blocks = (raw_len + 65534) / 65535;
  size_t z_len = 2 + raw_len + blocks * 5 + 4;
  uint8_t *z = malloc(z_len);
  if (!z) {
    free(raw);
    return -1;
  }
  size_t o = 0;
  z[o++] = 0x78;
  z[o++] = 0x01;
  uint32_t a = 1, b = 0;
  for (size_t pos = 0; pos < raw_len;) {
    size_t n = raw_len - pos > 65535 ? 65535 : raw_len - pos;
    z[o++] = (pos + n == raw_len) ? 1 : 0;
    z[o++] = (uint8_t) n;
    z[o++] = (uint8_t) (n >> 8);
    z[o++] = (uint8_t) ~n;
    z[o++] = (uint8_t) (~n >> 8);
    for (size_t i = 0; i < n; i++) {
      uint8_t v = raw[pos + i];
      z[o++] = v;
      a = (a + v) % 65521;
      b = (b + a) % 65521;
    }
    pos += n;
  }
  be32(z + o, (b << 16) | a);
  o += 4;

  uint8_t ihdr[13];
  be32(ihdr, (uint32_t) width);
  be32(ihdr + 4, (uint32_t) height);
  ihdr[8] = 8; /* bit depth */
  ihdr[9] = 2; /* RGB */
  ihdr[10] = ihdr[11] = ihdr[12] = 0;

  static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  int rc = -1;
  FILE *f = fopen(path, "wb");
  if (f) {
    rc = (fwrite(sig, 1, 8, f) == 8 && write_chunk(f, "IHDR", ihdr, 13) == 0 &&
          write_chunk(f, "IDAT", z, (uint32_t) o) == 0 && write_chunk(f, "IEND", NULL, 0) == 0)
             ? 0
             : -1;
    if (fclose(f) != 0)
      rc = -1;
  }
  free(raw);
  free(z);
  return rc;
}
