#pragma once
#include "nvs.h"
#include <string.h>

/* Each service owns one versioned blob: never assume multi-key atomicity. */
static inline esp_err_t service_store_read(const char *key, void *data,
                                           size_t size) {
  nvs_handle_t handle;
  esp_err_t err = nvs_open("airplay", NVS_READONLY, &handle);
  if (err != ESP_OK)
    return err;
  size_t actual = size;
  err = nvs_get_blob(handle, key, data, &actual);
  nvs_close(handle);
  if (err == ESP_OK && actual != size)
    return ESP_ERR_INVALID_SIZE;
  return err;
}

static inline esp_err_t service_store_write(const char *key, const void *data,
                                            size_t size) {
  if (size > 80)
    return ESP_ERR_INVALID_SIZE;
  nvs_handle_t handle;
  esp_err_t err = nvs_open("airplay", NVS_READWRITE, &handle);
  if (err != ESP_OK)
    return err;
  err = nvs_set_blob(handle, key, data, size);
  if (err == ESP_OK)
    err = nvs_commit(handle);
  nvs_close(handle);
  /* Reopen to verify the stored bytes, even when set/commit reports failure:
   * a write may already be durable. Callers invalidate their RAM snapshot. */
  uint8_t actual[80];
  esp_err_t read_err = service_store_read(key, actual, size);
  if (err != ESP_OK)
    return err;
  if (read_err != ESP_OK)
    return read_err;
  return memcmp(actual, data, size) ? ESP_FAIL : ESP_OK;
}
