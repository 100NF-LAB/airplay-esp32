#pragma once
#include "cJSON.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

esp_err_t usb_host_output_init(void);
/* Request streaming without waiting for device control transfers. */
void usb_host_output_set_active(bool active);
bool usb_host_output_available(void);
/* True only after the control worker has stopped and flushed the driver. */
bool usb_host_output_stopped(void);
uint32_t usb_host_output_sample_rate(void);
esp_err_t usb_host_output_write(const int16_t *pcm, size_t bytes,
                                uint32_t timeout_ms);
void usb_host_output_flush(void);
void usb_host_output_abort(void);
/* Explicit user retry; automatic route changes do not clear a fault latch. */
void usb_host_output_retry(void);
cJSON *usb_host_output_get_status(void);
