#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include "esp_err.h"
typedef int nvs_handle_t;
#define NVS_READONLY 0
#define NVS_READWRITE 1
static int host_bt_nvs_open_error, host_bt_nvs_set_error;
static inline int nvs_open(const char *name, int mode, nvs_handle_t *handle) {
  if (host_bt_nvs_open_error) return host_bt_nvs_open_error;
  *handle = 1; return ESP_OK;
}
static int host_bt_nvs_commit_error;
static bool host_bt_awake_exists;
static uint8_t host_bt_awake_saved, host_bt_awake_pending;
static inline int nvs_commit(nvs_handle_t handle) {
  if (host_bt_nvs_commit_error) return host_bt_nvs_commit_error;
  host_bt_awake_saved = host_bt_awake_pending; host_bt_awake_exists = true;
  return ESP_OK;
}
static inline void nvs_close(nvs_handle_t handle) {}
static inline int nvs_set_u8(nvs_handle_t h, const char *key, uint8_t value) {
  if (!strcmp(key, "awake")) {
    if (host_bt_nvs_set_error) return host_bt_nvs_set_error;
    host_bt_awake_pending = value;
  }
  return ESP_OK;
}
static inline int nvs_set_u32(nvs_handle_t h, const char *key, uint32_t value) { return ESP_OK; }
static inline int nvs_set_str(nvs_handle_t h, const char *key, const char *value) { return ESP_OK; }
static inline int nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *value) {
  if (!strcmp(key, "awake") && host_bt_awake_exists) {
    *value = host_bt_awake_saved; return ESP_OK;
  }
  return ESP_ERR_NOT_FOUND;
}
static inline int nvs_get_u32(nvs_handle_t h, const char *key, uint32_t *value) { return ESP_ERR_NOT_FOUND; }
static inline int nvs_get_str(nvs_handle_t h, const char *key, char *value, size_t *length) { return ESP_ERR_NOT_FOUND; }
