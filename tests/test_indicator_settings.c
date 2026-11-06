#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#define CONFIG_PRODUCT_ANYPLAY_CUBE 1
#include "settings.h"
#define NVS_NAMESPACE                "airplay"
#define NVS_KEY_INDICATOR_BRIGHTNESS "ind_bright"
#define NVS_READONLY                 0
#define NVS_READWRITE                1
#define ESP_ERR_NVS_NOT_FOUND        0x1102
typedef int nvs_handle_t;
static bool exists;
static uint8_t saved, pending;
static int open_error, set_error, commit_error;
static int nvs_open(const char *name, int mode, nvs_handle_t *handle) {
  assert(!strcmp(name, "airplay"));
  (void)mode;
  *handle = 1;
  return open_error;
}
static int nvs_get_u8(nvs_handle_t handle, const char *key, uint8_t *value) {
  (void)handle;
  assert(!strcmp(key, "ind_bright"));
  if (!exists)
    return ESP_ERR_NVS_NOT_FOUND;
  *value = saved;
  return ESP_OK;
}
static int nvs_set_u8(nvs_handle_t handle, const char *key, uint8_t value) {
  (void)handle;
  assert(!strcmp(key, "ind_bright"));
  pending = value;
  return set_error;
}
static int nvs_commit(nvs_handle_t handle) {
  (void)handle;
  if (commit_error)
    return commit_error;
  saved = pending;
  exists = true;
  return ESP_OK;
}
static void nvs_close(nvs_handle_t handle) {
  (void)handle;
}
#include "indicator_settings_under_test.inc"
int main(void) {
  uint8_t value = 255;
  assert(settings_get_indicator_brightness(NULL) == ESP_ERR_INVALID_ARG);
  open_error = ESP_ERR_NVS_NOT_FOUND;
  assert(settings_get_indicator_brightness(&value) == ESP_OK && value == 26);
  open_error = 0;
  assert(settings_get_indicator_brightness(&value) == ESP_OK && value == 26);
  assert(settings_set_indicator_brightness(0) == ESP_OK);
  assert(settings_get_indicator_brightness(&value) == ESP_OK && value == 0);
  assert(settings_set_indicator_brightness(255) == ESP_OK);
  assert(settings_get_indicator_brightness(&value) == ESP_OK && value == 255);
  set_error = -2;
  assert(settings_set_indicator_brightness(38) == -2 && saved == 255);
  set_error = 0;
  commit_error = -3;
  assert(settings_set_indicator_brightness(38) == -3 && saved == 255);
  open_error = -4;
  assert(settings_get_indicator_brightness(&value) == -4);
  assert(settings_set_indicator_brightness(38) == -4);
  puts("Indicator settings: 10% default, zero/full persistence and NVS "
       "failures passed");
  return 0;
}
