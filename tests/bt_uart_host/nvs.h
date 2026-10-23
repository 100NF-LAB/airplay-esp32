#pragma once
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
typedef int nvs_handle_t;
#define NVS_READONLY 0
#define NVS_READWRITE 1
static inline int nvs_open(const char *name, int mode, nvs_handle_t *handle) { *handle = 1; return ESP_OK; }
static inline int nvs_commit(nvs_handle_t handle) { return ESP_OK; }
static inline void nvs_close(nvs_handle_t handle) {}
static inline int nvs_set_u8(nvs_handle_t h, const char *key, uint8_t value) { return ESP_OK; }
static inline int nvs_set_u32(nvs_handle_t h, const char *key, uint32_t value) { return ESP_OK; }
static inline int nvs_set_str(nvs_handle_t h, const char *key, const char *value) { return ESP_OK; }
static inline int nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *value) { return ESP_ERR_NOT_FOUND; }
static inline int nvs_get_u32(nvs_handle_t h, const char *key, uint32_t *value) { return ESP_ERR_NOT_FOUND; }
static inline int nvs_get_str(nvs_handle_t h, const char *key, char *value, size_t *length) { return ESP_ERR_NOT_FOUND; }
