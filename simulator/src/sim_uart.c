/*
 * 860C display UI simulator - USART1 at frame level.
 *
 * Replaces firmware/860C_850C/src/usart1.c below the unchanged uart.c.
 * TX: the DMA transfer start hands the frame in the uart.c TX buffer to the
 * simulated motor. RX: a motor frame is checked with the firmware crc16() and
 * copied to the RX buffer only if the previous frame was consumed, as the
 * USART1 interrupt does. Bytes, baud rate and DMA timing are not simulated.
 *
 * Released under the GPL License, Version 3
 */
#include <stdio.h>
#include <string.h>

#include "sim_internal.h"

#include "uart.h"
#include "usart1.h"
#include "utils.h"

static uint8_t ui8_rx_buffer[UART_NUMBER_DATA_BYTES_TO_RECEIVE];
static volatile uint8_t ui8_received_package_flag;

void sim_uart_reset(void) {
  memset(ui8_rx_buffer, 0, sizeof ui8_rx_buffer);
  ui8_received_package_flag = 0;
}

void usart1_init(void) { sim_uart_reset(); }

uint8_t *usart1_get_rx_buffer(void) { return ui8_rx_buffer; }

uint8_t usart1_received_package(void) { return ui8_received_package_flag; }

void usart1_reset_received_package(void) { ui8_received_package_flag = 0; }

void usart1_start_dma_transfer(uint8_t ui8_len) {
  const uint8_t *tx = uart_get_tx_buffer();
  sim_trace_frame("display->motor", tx, ui8_len, NULL);
  sim_motor_receive(tx, ui8_len);
}

void sim_uart_from_motor(const uint8_t *frame, int len) {
  if (len < 2 || frame[0] != 0x43) {
    sim_trace_frame("motor->display", frame, len, "dropped: no start byte");
    return;
  }
  int l = frame[1];
  if (l < 3 || l + 2 > len || l + 2 > UART_NUMBER_DATA_BYTES_TO_RECEIVE) {
    sim_trace_frame("motor->display", frame, len, "dropped: bad length");
    return;
  }

  uint16_t crc = 0xffff;
  for (int i = 0; i < l; i++)
    crc16(frame[i], &crc);
  if (((((uint16_t) frame[l + 1]) << 8) + ((uint16_t) frame[l])) != crc) {
    sim_trace_frame("motor->display", frame, l + 2, "dropped: CRC error");
    return;
  }

  if (ui8_received_package_flag) {
    sim_trace_frame("motor->display", frame, l + 2, "dropped: previous frame not consumed");
    return;
  }

  memcpy(ui8_rx_buffer, frame, l + 2);
  ui8_received_package_flag = 1;
  sim_trace_frame("motor->display", frame, l + 2, NULL);
}

void sim_trace_frame(const char *dir, const uint8_t *frame, int len, const char *note) {
  if (!sim_trace_uart)
    return;
  char hex[3 * 96 + 1];
  int n = 0;
  for (int i = 0; i < len && i < 96; i++)
    n += snprintf(hex + n, sizeof hex - n, "%02X ", frame[i]);
  if (n > 0)
    hex[n - 1] = 0;
  else
    hex[0] = 0;
  sim_log("uart %s: %s%s%s", dir, hex, note ? "  <- " : "", note ? note : "");
}

uint16_t sim_crc16_modbus(const uint8_t *data, int len) {
  uint16_t crc = 0xFFFF;
  for (int i = 0; i < len; i++) {
    crc ^= data[i];
    for (int b = 0; b < 8; b++)
      crc = (crc & 1) ? (uint16_t) ((crc >> 1) ^ 0xA001) : (uint16_t) (crc >> 1);
  }
  return crc;
}
