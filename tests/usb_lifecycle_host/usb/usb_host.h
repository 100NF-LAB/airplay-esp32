#pragma once
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include <stdint.h>
typedef void *usb_host_client_handle_t;
typedef void *usb_device_handle_t;
typedef struct {
  int event;
  struct {
    uint8_t address;
  } new_dev;
  struct {
    void *dev_hdl;
  } dev_gone;
} usb_host_client_event_msg_t;
typedef struct {
  int intr_flags;
} usb_host_config_t;
typedef struct {
  int max_num_event_msg;
  struct {
    void (*client_event_callback)(const usb_host_client_event_msg_t *, void *);
  } async;
} usb_host_client_config_t;
typedef struct {
  int speed;
  struct {
    void *dev_hdl;
  } parent;
} usb_device_info_t;
typedef struct {
  uint8_t bDeviceClass;
} usb_device_desc_t;
typedef struct {
  uint8_t bLength, bDescriptorType;
  uint16_t wTotalLength;
} usb_config_desc_t;
#define USB_HOST_CLIENT_EVENT_NEW_DEV       1
#define USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS 1
#define USB_SPEED_FULL                      1
#define ESP_INTR_FLAG_LEVEL1                1
#define tskNO_AFFINITY                      -1
esp_err_t usb_host_install(const usb_host_config_t *);
esp_err_t usb_host_uninstall(void);
esp_err_t usb_host_client_register(const usb_host_client_config_t *,
                                   usb_host_client_handle_t *);
esp_err_t usb_host_client_deregister(usb_host_client_handle_t);
esp_err_t usb_host_client_handle_events(usb_host_client_handle_t, TickType_t);
esp_err_t usb_host_lib_handle_events(TickType_t, uint32_t *);
esp_err_t usb_host_device_free_all(void);
esp_err_t usb_host_device_open(usb_host_client_handle_t, uint8_t,
                               usb_device_handle_t *);
esp_err_t usb_host_device_close(usb_host_client_handle_t, usb_device_handle_t);
esp_err_t usb_host_device_info(usb_device_handle_t, usb_device_info_t *);
esp_err_t usb_host_get_device_descriptor(usb_device_handle_t,
                                         const usb_device_desc_t **);
esp_err_t usb_host_get_active_config_descriptor(usb_device_handle_t,
                                                const usb_config_desc_t **);
