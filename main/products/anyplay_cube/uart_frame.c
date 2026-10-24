#include "uart_frame.h"
#include <string.h>

uint16_t uart_frame_crc16(const uint8_t *data, size_t length) {
  uint16_t crc = 0xffff;
  for (size_t i = 0; i < length; ++i) {
    crc ^= (uint16_t)data[i] << 8;
    for (unsigned b = 0; b < 8; ++b)
      crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
  }
  return crc;
}

size_t uart_frame_encode(const uint8_t *json, size_t length, uint8_t *wire,
                         size_t capacity) {
  if (!json || !wire || !length || length > UART_FRAME_MAX_JSON ||
      capacity < length + 2 + (length + 2) / 254 + 2)
    return 0;
  uint16_t crc = uart_frame_crc16(json, length);
  size_t out = 1, code_at = 0;
  uint8_t code = 1;
  for (size_t i = 0; i < length + 2; ++i) {
    uint8_t byte = i < length
                       ? json[i]
                       : (i == length ? (uint8_t)crc : (uint8_t)(crc >> 8));
    if (!byte) {
      wire[code_at] = code;
      code_at = out++;
      code = 1;
    } else {
      wire[out++] = byte;
      if (++code == 0xff) {
        wire[code_at] = code;
        code_at = out++;
        code = 1;
      }
    }
  }
  wire[code_at] = code;
  wire[out++] = 0;
  return out;
}

void uart_frame_resync(uart_frame_rx_t *rx) {
  rx->length = 0;
  rx->discarding = true;
}

uart_frame_result_t uart_frame_tick(uart_frame_rx_t *rx, uint64_t now_ms) {
  if (rx->length &&
      (now_ms - rx->last_ms > 100 || now_ms - rx->started_ms > 300)) {
    uart_frame_resync(rx);
    return UART_FRAME_TIMEOUT;
  }
  return UART_FRAME_NONE;
}

uart_frame_result_t uart_frame_feed(uart_frame_rx_t *rx, uint8_t byte,
                                    uint64_t now_ms, char *json,
                                    size_t capacity, size_t *length) {
  uart_frame_result_t timed = uart_frame_tick(rx, now_ms);
  if (rx->discarding) {
    if (!byte)
      rx->discarding = false;
    return timed;
  }
  if (byte) {
    if (rx->length == UART_FRAME_MAX_COBS) {
      uart_frame_resync(rx);
      return UART_FRAME_OVERSIZE;
    }
    if (!rx->length)
      rx->started_ms = now_ms;
    rx->last_ms = now_ms;
    rx->encoded[rx->length++] = byte;
    return timed;
  }
  if (!rx->length)
    return timed;
  size_t input_length = rx->length;
  rx->length = 0;
  uint8_t raw[UART_FRAME_MAX_RAW];
  size_t in = 0, out = 0;
  while (in < input_length) {
    uint8_t code = rx->encoded[in++];
    size_t block = code - 1;
    if (!code || block > input_length - in)
      return UART_FRAME_COBS_ERROR;
    if (block > sizeof(raw) - out)
      return UART_FRAME_OVERSIZE;
    memcpy(raw + out, rx->encoded + in, block);
    out += block;
    in += block;
    if (code != 0xff && in < input_length) {
      if (out == sizeof(raw))
        return UART_FRAME_OVERSIZE;
      raw[out++] = 0;
    }
  }
  if (out < 3)
    return UART_FRAME_COBS_ERROR;
  size_t n = out - 2;
  if (n > UART_FRAME_MAX_JSON || capacity <= n)
    return UART_FRAME_OVERSIZE;
  uint16_t expected = (uint16_t)(raw[n] | (uint16_t)raw[n + 1] << 8);
  if (uart_frame_crc16(raw, n) != expected)
    return UART_FRAME_CRC_ERROR;
  memcpy(json, raw, n);
  json[n] = 0;
  *length = n;
  return UART_FRAME_READY;
}
