#include "name_follow.h"

#include "sdkconfig.h"
#include "airplay_identity.h"
#include "nvs.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <ctype.h>
#include <string.h>

/* Keep the existing device_name key and type; add only the opt-in boolean. */
#define NAME_NAMESPACE "airplay"
#define NAME_KEY       "device_name"
#define FOLLOW_KEY     "name_follow"

static SemaphoreHandle_t name_lock;
static name_follow_status_t state;
static bool loaded;
static char peer_address[18];
static uint64_t retry_at;

static bool is_address(const char *name) {
  if (strlen(name) != 17)
    return false;
  for (size_t i = 0; i < 17; ++i) {
    if (i % 3 == 2) {
      if (name[i] != ':' && name[i] != '-')
        return false;
    } else if (!isxdigit((unsigned char)name[i])) {
      return false;
    }
  }
  return true;
}

/* Bluetooth names may exceed our existing 64-byte NVS/device-name limit.
 * Reject malformed UTF-8 and truncate only at a complete code point. */
static bool normalize_name(const char *source, char *out, bool truncate) {
  if (!source)
    return false;
  size_t length = strlen(source), used = 0;
  bool meaningful = false, clipped = false;
  if (!length || (!truncate && length > NAME_FOLLOW_NAME_BYTES))
    return false;
  for (size_t i = 0; i < length;) {
    const unsigned char *p = (const unsigned char *)source + i;
    size_t size = p[0] < 0x80                    ? 1
                  : p[0] >= 0xc2 && p[0] <= 0xdf ? 2
                  : p[0] >= 0xe0 && p[0] <= 0xef ? 3
                  : p[0] >= 0xf0 && p[0] <= 0xf4 ? 4
                                                 : 0;
    if (!size || i + size > length || p[0] < 0x20 || p[0] == 0x7f)
      return false;
    for (size_t j = 1; j < size; ++j)
      if ((p[j] & 0xc0) != 0x80)
        return false;
    if ((size == 3 &&
         ((p[0] == 0xe0 && p[1] < 0xa0) || (p[0] == 0xed && p[1] >= 0xa0))) ||
        (size == 4 &&
         ((p[0] == 0xf0 && p[1] < 0x90) || (p[0] == 0xf4 && p[1] >= 0x90))))
      return false;
    if (!clipped && used + size <= NAME_FOLLOW_NAME_BYTES) {
      memcpy(out + used, p, size);
      used += size;
      meaningful |= size > 1 || p[0] != ' ';
    } else {
      clipped = true;
    }
    i += size;
  }
  out[used] = 0;
  return meaningful && (!truncate || !is_address(out));
}

static esp_err_t load_locked(void) {
  if (loaded)
    return ESP_OK;
  nvs_handle_t nvs;
  esp_err_t err = nvs_open(NAME_NAMESPACE, NVS_READONLY, &nvs);
  if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND)
    return err;
  char name[NAME_FOLLOW_NAME_BYTES + 1] = CONFIG_DEVICE_MODEL_DISP;
  uint8_t enabled = 0;
  if (err == ESP_OK) {
    size_t size = sizeof(name);
    err = nvs_get_str(nvs, NAME_KEY, name, &size);
    if (err == ESP_ERR_NVS_NOT_FOUND)
      err = ESP_OK;
    if (err == ESP_OK) {
      err = nvs_get_u8(nvs, FOLLOW_KEY, &enabled);
      if (err == ESP_ERR_NVS_NOT_FOUND)
        err = ESP_OK;
    }
    nvs_close(nvs);
    if (err != ESP_OK)
      return err;
  }
  if (strcmp(state.name, name)) {
    state.advertised = false;
    airplay_identity_name_changed();
  }
  strcpy(state.name, name);
  state.enabled = enabled != 0;
  loaded = true;
  return ESP_OK;
}

/* NVS is not a multi-key transaction. Save policy independently; the worker
 * updates device_name afterward. A failed write/commit may still be durable,
 * so invalidate the RAM snapshot and read the actual values before reuse. */
static esp_err_t save_policy_locked(bool enabled) {
  if (state.enabled == enabled)
    return ESP_OK;
  nvs_handle_t nvs;
  esp_err_t err = nvs_open(NAME_NAMESPACE, NVS_READWRITE, &nvs);
  if (err != ESP_OK)
    return err;
  err = nvs_set_u8(nvs, FOLLOW_KEY, enabled);
  if (err == ESP_OK)
    err = nvs_commit(nvs);
  nvs_close(nvs);
  if (err == ESP_OK) {
    state.enabled = enabled;
    state.sync_error = false;
    retry_at = 0;
  } else {
    loaded = false;
  }
  return err;
}

static esp_err_t save_name_locked(const char *name) {
  if (!strcmp(state.name, name))
    return ESP_OK;
  nvs_handle_t nvs;
  esp_err_t err = nvs_open(NAME_NAMESPACE, NVS_READWRITE, &nvs);
  if (err != ESP_OK)
    return err;
  err = nvs_set_str(nvs, NAME_KEY, name);
  if (err == ESP_OK)
    err = nvs_commit(nvs);
  nvs_close(nvs);
  airplay_identity_name_changed();
  if (err == ESP_OK) {
    strcpy(state.name, name);
    state.sync_error = false;
    state.advertised = false;
    retry_at = 0;
  } else {
    loaded = false;
  }
  return err;
}

static void process_pending(void) {
  if (!name_lock || !xSemaphoreTake(name_lock, pdMS_TO_TICKS(100)))
    return;
  uint64_t now = (uint64_t)esp_timer_get_time() / 1000;
  if (load_locked() == ESP_OK && now >= retry_at) {
    if (state.enabled && state.connected && state.speaker_name[0]) {
      esp_err_t err = save_name_locked(state.speaker_name);
      state.sync_error = err != ESP_OK;
      if (err != ESP_OK)
        retry_at = now + 5000;
    }
    state.advertised = airplay_identity_is_advertised();
  }
  xSemaphoreGive(name_lock);
}

static void name_task(void *argument) {
  (void)argument;
  for (;;) {
    process_pending();
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}

esp_err_t name_follow_init(void) {
  if (name_lock)
    return ESP_OK;
  name_lock = xSemaphoreCreateMutex();
  if (!name_lock)
    return ESP_ERR_NO_MEM;
  /* Read failures do not prevent audio startup; status/save expose the error
   * and the background worker retries rather than overwriting stored values. */
  if (xTaskCreate(name_task, "name-follow", 4096, NULL, 3, NULL) != pdPASS) {
    vSemaphoreDelete(name_lock);
    name_lock = NULL;
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}

esp_err_t name_follow_get_status(name_follow_status_t *status) {
  if (!status)
    return ESP_ERR_INVALID_ARG;
  if (!name_lock || !xSemaphoreTake(name_lock, pdMS_TO_TICKS(100)))
    return ESP_ERR_INVALID_STATE;
  esp_err_t err = load_locked();
  if (err == ESP_OK) {
    *status = state;
    status->advertised = airplay_identity_is_advertised();
    status->synced = state.enabled && state.connected &&
                     state.speaker_name[0] &&
                     !strcmp(state.name, state.speaker_name);
  }
  xSemaphoreGive(name_lock);
  return err;
}

esp_err_t name_follow_set_enabled(bool enabled) {
  if (!name_lock || !xSemaphoreTake(name_lock, pdMS_TO_TICKS(100)))
    return ESP_ERR_INVALID_STATE;
  esp_err_t err = load_locked();
  if (err == ESP_OK)
    err = save_policy_locked(enabled);
  xSemaphoreGive(name_lock);
  return err;
}

esp_err_t name_follow_set_manual_name(const char *name) {
  char checked[NAME_FOLLOW_NAME_BYTES + 1];
  if (!normalize_name(name, checked, false))
    return ESP_ERR_INVALID_ARG;
  if (!name_lock || !xSemaphoreTake(name_lock, pdMS_TO_TICKS(100)))
    return ESP_ERR_INVALID_STATE;
  esp_err_t err = load_locked();
  if (err == ESP_OK)
    err = state.enabled ? ESP_ERR_INVALID_STATE : save_name_locked(checked);
  xSemaphoreGive(name_lock);
  return err;
}

void name_follow_peer_update(bool connected, const char *address,
                             const char *friendly_name) {
  if (!name_lock || !xSemaphoreTake(name_lock, 0))
    return;
  char next[NAME_FOLLOW_NAME_BYTES + 1] = {0};
  connected = connected && address && is_address(address);
  if (connected && !normalize_name(friendly_name, next, true))
    next[0] = 0;
  if (!connected || strcmp(peer_address, address))
    state.speaker_name[0] = 0;
  state.connected = connected;
  if (connected) {
    strcpy(peer_address, address);
    if (next[0] && strcmp(next, state.speaker_name)) {
      strcpy(state.speaker_name, next);
      retry_at = 0;
    }
  } else {
    peer_address[0] = 0;
  }
  xSemaphoreGive(name_lock);
}
