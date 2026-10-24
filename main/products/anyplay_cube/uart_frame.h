#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UART_FRAME_MAX_JSON 1024U
#define UART_FRAME_MAX_RAW  (UART_FRAME_MAX_JSON + 2U)
#define UART_FRAME_MAX_COBS \
  (UART_FRAME_MAX_RAW + UART_FRAME_MAX_RAW / 254U + 1U)
#define UART_FRAME_MAX_WIRE (UART_FRAME_MAX_COBS + 1U)

typedef enum {
  UART_FRAME_NONE,
  UART_FRAME_READY,
  UART_FRAME_CRC_ERROR,
  UART_FRAME_COBS_ERROR,
  UART_FRAME_OVERSIZE,
  UART_FRAME_TIMEOUT
} uart_frame_result_t;

typedef struct {
  uint8_t encoded[UART_FRAME_MAX_COBS];
  size_t length;
  uint64_t started_ms, last_ms;
  bool discarding;
} uart_frame_rx_t;

uint16_t uart_frame_crc16(const uint8_t *data, size_t length);
size_t uart_frame_encode(const uint8_t *json, size_t length, uint8_t *wire,
                         size_t capacity);
/* Feed and tick use monotonic milliseconds. On READY, json is NUL terminated.
 */
uart_frame_result_t uart_frame_feed(uart_frame_rx_t *rx, uint8_t byte,
                                    uint64_t now_ms, char *json,
                                    size_t capacity, size_t *length);
uart_frame_result_t uart_frame_tick(uart_frame_rx_t *rx, uint64_t now_ms);
/* UART errors discard through the next delimiter, rather than accepting tails.
 */
void uart_frame_resync(uart_frame_rx_t *rx);
