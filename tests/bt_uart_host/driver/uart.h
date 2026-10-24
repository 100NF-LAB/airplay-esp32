#pragma once
#include <stddef.h>
#include <stdint.h>
#include "freertos/queue.h"
#define UART_NUM_1 1
#define UART_DATA_8_BITS 3
#define UART_PARITY_DISABLE 0
#define UART_STOP_BITS_1 1
#define UART_HW_FLOWCTRL_DISABLE 0
#define UART_SCLK_DEFAULT 0
#define UART_PIN_NO_CHANGE -1
#define UART_FIFO_OVF 1
#define UART_BUFFER_FULL 2
#define UART_FRAME_ERR 3
#define UART_PARITY_ERR 4
#define UART_BREAK 5
typedef struct { int type; size_t size; } uart_event_t;
typedef struct { int baud_rate, data_bits, parity, stop_bits, flow_ctrl, rx_flow_ctrl_thresh, source_clk; } uart_config_t;
int uart_write_bytes(int port, const void *bytes, size_t length);
static inline int uart_read_bytes(int port, void *bytes, size_t length, TickType_t ticks) { return 0; }
static inline int uart_flush_input(int port) { return 0; }
static inline int uart_param_config(int port, const uart_config_t *config) { return 0; }
static inline int uart_set_pin(int port, int tx, int rx, int rts, int cts) { return 0; }
static inline int uart_driver_install(int port, int rx, int tx, int length, QueueHandle_t *queue, int flags) {
  if (queue) *queue = xQueueCreate(16, sizeof(uart_event_t)); return 0;
}
static inline int uart_driver_delete(int port) { return 0; }
