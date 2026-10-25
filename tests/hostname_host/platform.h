#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef int esp_err_t;
#define ESP_OK                     0
#define ESP_FAIL                   -1
#define ESP_ERR_INVALID_ARG        0x102
#define ESP_ERR_INVALID_STATE      0x103
#define ESP_ERR_NO_MEM             0x101
#define ESP_ERR_NVS_NOT_FOUND      0x1102
#define ESP_ERR_NVS_TYPE_MISMATCH  0x1103
#define ESP_ERR_NVS_INVALID_LENGTH 0x110c
#define ESP_MAC_WIFI_STA           0
#define MDNS_NAME_BUF_LEN          69
#define ESP_LOGE(...)              ((void)0)
#define ESP_LOGW(...)              ((void)0)
#define ESP_LOGI(...)              ((void)0)

typedef unsigned nvs_handle_t;
typedef enum { NVS_READONLY, NVS_READWRITE } nvs_open_mode_t;
const char *esp_err_to_name(esp_err_t err);
esp_err_t esp_read_mac(uint8_t *mac, int type);
esp_err_t nvs_open(const char *name, nvs_open_mode_t mode,
                   nvs_handle_t *handle);
void nvs_close(nvs_handle_t handle);
esp_err_t nvs_get_str(nvs_handle_t handle, const char *key, char *value,
                      size_t *length);
esp_err_t nvs_set_str(nvs_handle_t handle, const char *key, const char *value);
esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key);
esp_err_t nvs_commit(nvs_handle_t handle);
esp_err_t mdns_hostname_get(char *hostname);
