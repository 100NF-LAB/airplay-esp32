#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <wchar.h>
typedef void *uac_host_device_handle_t;
typedef int uac_host_device_event_t;
typedef int uac_host_driver_event_t;
#define UAC_HOST_DRIVER_EVENT_DISCONNECTED   1
#define UAC_HOST_DEVICE_EVENT_TRANSFER_ERROR 2
#define UAC_HOST_DRIVER_EVENT_TX_CONNECTED   3
#define UAC_STR_DESC_MAX_LENGTH              32
typedef struct {
  uint8_t addr, iface_num;
  size_t buffer_size, buffer_threshold;
  void (*callback)(uac_host_device_handle_t, uac_host_device_event_t, void *);
} uac_host_device_config_t;
typedef struct {
  wchar_t iProduct[32];
} uac_host_dev_info_t;
typedef struct {
  unsigned channels, bit_resolution, sample_freq;
} uac_host_stream_config_t;
typedef struct {
  bool create_background_task;
  unsigned task_priority, stack_size;
  int core_id;
  void (*callback)(uint8_t, uint8_t, uac_host_driver_event_t, void *);
} uac_host_driver_config_t;
esp_err_t uac_host_install(const uac_host_driver_config_t *);
esp_err_t uac_host_uninstall(void);
esp_err_t uac_host_device_open(const uac_host_device_config_t *,
                               uac_host_device_handle_t *);
esp_err_t uac_host_device_close(uac_host_device_handle_t);
esp_err_t uac_host_get_device_info(uac_host_device_handle_t,
                                   uac_host_dev_info_t *);
esp_err_t uac_host_device_start(uac_host_device_handle_t,
                                const uac_host_stream_config_t *);
esp_err_t uac_host_device_stop(uac_host_device_handle_t);
esp_err_t uac_host_device_write(uac_host_device_handle_t, uint8_t *, uint32_t,
                                uint32_t);
