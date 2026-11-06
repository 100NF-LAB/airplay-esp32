#include "airplay_identity.h"

#include "sdkconfig.h"
#include "service_store.h"
#include "settings.h"
#include "mdns_airplay.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdint.h>
#include <string.h>

typedef struct {
  const char *icon;
  const char *model;
} icon_t;
static const icon_t icons[] = {
    {"homepod", "AudioAccessory1,1"},
    {"homepod_mini", "AudioAccessory5,1"},
    {"homepod_2", "AudioAccessory6,1"},
    {"apple_tv", "AppleTV14,1"},
    {"airport_express", "AirPort10,115"},
    {"mac_mini", "Macmini9,1"},
    {"imac", "iMac21,1"},
    {"macbook_pro", "MacBookPro18,1"},
    {"speaker", "ShairportSync"},
};
/* Version, preset, disconnected warning, battery warning, critical-only. */
static uint8_t config[5] = {1, 1, 1, 1, 0};
static unsigned model_index = 1;
static SemaphoreHandle_t identity_lock;
static bool config_loaded, advertised;
static uint64_t retry_at;
static uint32_t input_generation = 1, observed_generation;
enum { BATTERY_UNKNOWN, BATTERY_NORMAL, BATTERY_WARNING, BATTERY_CRITICAL };
/* One atomic snapshot prevents a new connection from inheriting the previous
 * connection's battery state while the UART worker posts an update. */
static unsigned bt_mailbox;
#define BT_CONNECTED_FLAG 4U
static char base_name[65], display_name[AIRPLAY_IDENTITY_NAME_BYTES + 1];
static char announced_base[65], announced_name[AIRPLAY_IDENTITY_NAME_BYTES + 1];
static const char *announced_model;

static int icon_index(const char *icon) {
  for (size_t i = 0; i < sizeof(icons) / sizeof(icons[0]); ++i)
    if (!strcmp(icons[i].icon, icon))
      return (int)i;
  return -1;
}

static bool valid_config(const uint8_t value[5]) {
  return value[0] == 1 && value[1] < sizeof(icons) / sizeof(icons[0]) &&
         value[2] <= 1 && value[3] <= 1 && value[4] <= 1;
}

static esp_err_t load_locked(void) {
  if (config_loaded)
    return ESP_OK;
  uint8_t value[5] = {1, 1, 1, 1, 0};
  esp_err_t err = service_store_read("ap_identity", value, sizeof(value));
  if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND)
    return err;
  if (!valid_config(value))
    return ESP_ERR_INVALID_STATE;
  memcpy(config, value, sizeof(config));
  __atomic_store_n(&model_index, config[1], __ATOMIC_RELEASE);
  config_loaded = true;
  __atomic_store_n(&advertised, false, __ATOMIC_RELEASE);
  return ESP_OK;
}

/* Saved names have a 64-byte limit. Reserve RAOP's 13-byte MAC@ prefix,
 * and never split a UTF-8 code point while fitting its 63-byte DNS label. */
static void copy_name(char *out, size_t size, const char *name) {
  size_t length = strlen(name), count = length < size - 1 ? length : size - 1;
  while (count && count < length &&
         (((const unsigned char *)name)[count] & 0xc0) == 0x80)
    --count;
  memcpy(out, name, count);
  out[count] = 0;
}

static void compose_locked(void) {
  uint32_t generation = __atomic_load_n(&input_generation, __ATOMIC_ACQUIRE);
  if (!base_name[0] || generation != observed_generation) {
    settings_get_device_name(base_name, sizeof(base_name));
    observed_generation = generation;
  }
  const char *prefix = "";
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  unsigned mailbox = __atomic_load_n(&bt_mailbox, __ATOMIC_ACQUIRE);
  bool connected = (mailbox & BT_CONNECTED_FLAG) != 0;
  unsigned battery = mailbox & (BT_CONNECTED_FLAG - 1);
  if (config[2] && !connected)
    prefix = "\xe2\x9a\xa0\xef\xb8\x8f "; /* warning sign */
  else if (connected && config[3] &&
           (battery == BATTERY_CRITICAL ||
            (!config[4] && battery == BATTERY_WARNING)))
    prefix = "\xf0\x9f\xaa\xab "; /* low battery */
#endif
  size_t prefix_bytes = strlen(prefix);
  memcpy(display_name, prefix, prefix_bytes);
  copy_name(display_name + prefix_bytes, sizeof(display_name) - prefix_bytes,
            base_name);
  bool same = announced_model == icons[config[1]].model &&
              !strcmp(announced_base, base_name) &&
              !strcmp(announced_name, display_name);
  __atomic_store_n(&advertised, same, __ATOMIC_RELEASE);
}

static void process_identity(void) {
  if (!identity_lock || !xSemaphoreTake(identity_lock, pdMS_TO_TICKS(100)))
    return;
  uint64_t now = (uint64_t)esp_timer_get_time() / 1000;
  compose_locked();
  if (now >= retry_at) {
    esp_err_t err = load_locked();
    if (err == ESP_OK) {
      compose_locked();
      if (!__atomic_load_n(&advertised, __ATOMIC_ACQUIRE)) {
        const char *model = icons[config[1]].model;
        err = mdns_airplay_update_identity(base_name, display_name, model);
        if (err == ESP_OK) {
          strcpy(announced_base, base_name);
          strcpy(announced_name, display_name);
          announced_model = model;
          compose_locked();
        }
      }
    }
    retry_at = err == ESP_OK ? 0 : now + 5000;
  }
  xSemaphoreGive(identity_lock);
}

static void identity_task(void *argument) {
  (void)argument;
  for (;;) {
    process_identity();
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}

esp_err_t airplay_identity_init(void) {
  if (identity_lock)
    return ESP_OK;
  identity_lock = xSemaphoreCreateMutex();
  if (!identity_lock)
    return ESP_ERR_NO_MEM;
  /* Audio may start on defaults after an NVS read error. The API exposes the
   * error, and the worker retries without overwriting the saved settings. */
  load_locked();
  compose_locked();
  if (xTaskCreate(identity_task, "airplay-id", 4096, NULL, 3, NULL) != pdPASS) {
    vSemaphoreDelete(identity_lock);
    identity_lock = NULL;
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}

const char *airplay_identity_get_model(void) {
  return icons[__atomic_load_n(&model_index, __ATOMIC_ACQUIRE)].model;
}

esp_err_t airplay_identity_get_name(char *out, size_t size) {
  if (!out || !size)
    return ESP_ERR_INVALID_ARG;
  if (!identity_lock) {
    char name[65];
    settings_get_device_name(name, sizeof(name));
    copy_name(out,
              size < AIRPLAY_IDENTITY_NAME_BYTES + 1
                  ? size
                  : AIRPLAY_IDENTITY_NAME_BYTES + 1,
              name);
    return ESP_OK;
  }
  if (!xSemaphoreTake(identity_lock, pdMS_TO_TICKS(100)))
    return ESP_ERR_INVALID_STATE;
  compose_locked();
  copy_name(out, size, display_name);
  xSemaphoreGive(identity_lock);
  return ESP_OK;
}

esp_err_t airplay_identity_get_status(airplay_identity_status_t *status) {
  if (!status)
    return ESP_ERR_INVALID_ARG;
  if (!identity_lock || !xSemaphoreTake(identity_lock, pdMS_TO_TICKS(100)))
    return ESP_ERR_INVALID_STATE;
  esp_err_t err = load_locked();
  if (err == ESP_OK) {
    compose_locked();
    *status = (airplay_identity_status_t){
        .icon = icons[config[1]].icon,
        .model = icons[config[1]].model,
        .advertised = __atomic_load_n(&advertised, __ATOMIC_ACQUIRE),
        .disconnected_warning = config[2] != 0,
        .battery_warning = config[3] != 0,
        .battery_critical_only = config[4] != 0,
    };
    strcpy(status->name, display_name);
  }
  xSemaphoreGive(identity_lock);
  return err;
}

esp_err_t airplay_identity_set(const char *icon,
                               const bool *disconnected_warning,
                               const bool *battery_warning,
                               const bool *battery_critical_only) {
  int selected = icon ? icon_index(icon) : -1;
  if ((icon && selected < 0) || (!icon && !disconnected_warning &&
                                 !battery_warning && !battery_critical_only))
    return ESP_ERR_INVALID_ARG;
#ifndef CONFIG_PRODUCT_ANYPLAY_CUBE
  if (disconnected_warning || battery_warning || battery_critical_only)
    return ESP_ERR_INVALID_ARG;
#endif
  if (!identity_lock || !xSemaphoreTake(identity_lock, pdMS_TO_TICKS(100)))
    return ESP_ERR_INVALID_STATE;
  esp_err_t err = load_locked();
  if (err == ESP_OK) {
    uint8_t next[5];
    memcpy(next, config, sizeof(next));
    if (icon)
      next[1] = (uint8_t)selected;
    if (disconnected_warning)
      next[2] = *disconnected_warning;
    if (battery_warning)
      next[3] = *battery_warning;
    if (battery_critical_only)
      next[4] = *battery_critical_only;
    if (memcmp(next, config, sizeof(next))) {
      err = service_store_write("ap_identity", next, sizeof(next));
      if (err == ESP_OK) {
        memcpy(config, next, sizeof(config));
        __atomic_store_n(&model_index, config[1], __ATOMIC_RELEASE);
      } else {
        config_loaded = false;
      }
      retry_at = 0;
      compose_locked();
    }
  }
  xSemaphoreGive(identity_lock);
  return err;
}

bool airplay_identity_is_advertised(void) {
  return __atomic_load_n(&advertised, __ATOMIC_ACQUIRE);
}

void airplay_identity_name_changed(void) {
  __atomic_add_fetch(&input_generation, 1, __ATOMIC_RELEASE);
  __atomic_store_n(&advertised, false, __ATOMIC_RELEASE);
}

void airplay_identity_bt_update(bool connected, const char *battery_state) {
  unsigned battery = BATTERY_UNKNOWN;
  if (connected && battery_state) {
    if (!strcmp(battery_state, "normal"))
      battery = BATTERY_NORMAL;
    else if (!strcmp(battery_state, "warning"))
      battery = BATTERY_WARNING;
    else if (!strcmp(battery_state, "critical"))
      battery = BATTERY_CRITICAL;
  }
  unsigned next = (connected ? BT_CONNECTED_FLAG : 0) | battery;
  if (__atomic_exchange_n(&bt_mailbox, next, __ATOMIC_ACQ_REL) != next)
    airplay_identity_name_changed();
}
