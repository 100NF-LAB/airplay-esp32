#include "output_route.h"
#include "usb_host_output.h"
#include "usb_output_policy.h"
#include "bt_uart.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static bool automatic = true;
static bool active_usb, transitioning;
static SemaphoreHandle_t config_lock, route_lock;
static bool playback_active;
static int32_t applied_gain;
static bool update_locked(void);
static void idle_manager(void *arg) {
  (void)arg;
  for (;;) {
    if (xSemaphoreTake(route_lock, pdMS_TO_TICKS(10))) {
      if (!playback_active)
        update_locked();
      xSemaphoreGive(route_lock);
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}
static output_route_policy_t policy;
typedef struct {
  uint8_t version;
  uint8_t auto_usb;
  uint8_t reserved[2];
} output_route_record_t;

static esp_err_t load_policy(void) {
  nvs_handle_t handle;
  esp_err_t err = nvs_open("airplay", NVS_READONLY, &handle);
  if (err == ESP_ERR_NVS_NOT_FOUND)
    return ESP_OK;
  if (err != ESP_OK)
    return err;
  output_route_record_t record = {0};
  size_t length = sizeof(record);
  err = nvs_get_blob(handle, "usb_route", &record, &length);
  nvs_close(handle);
  if (err == ESP_OK) {
    if (length != sizeof(record) || record.version != 1 ||
        record.auto_usb > 1 || record.reserved[0] || record.reserved[1])
      return ESP_ERR_INVALID_STATE;
    __atomic_store_n(&automatic, record.auto_usb != 0, __ATOMIC_RELEASE);
  }
  return err == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : err;
}
esp_err_t output_route_init(void) {
  if (config_lock)
    return ESP_OK;
  config_lock = xSemaphoreCreateMutex();
  route_lock = xSemaphoreCreateMutex();
  if (!config_lock || !route_lock)
    return ESP_ERR_NO_MEM;
  esp_err_t err = load_policy();
  if (err != ESP_OK)
    ESP_LOGW("output_route", "Cannot load USB preference: %s",
             esp_err_to_name(err));
  err = usb_host_output_init();
  if (err != ESP_OK)
    ESP_LOGW("output_route", "USB unavailable, Bluetooth retained: %s",
             esp_err_to_name(err));
  if (xTaskCreate(idle_manager, "output_route", 3072, NULL, 3, NULL) != pdPASS)
    return ESP_ERR_NO_MEM;
  /* USB failure must never prevent the ordinary Bluetooth output booting. */
  return ESP_OK;
}
esp_err_t output_route_set_auto(bool enabled) {
  if (!config_lock || !xSemaphoreTake(config_lock, pdMS_TO_TICKS(100)))
    return ESP_ERR_INVALID_STATE;
  bool previous = __atomic_load_n(&automatic, __ATOMIC_ACQUIRE);
  nvs_handle_t handle;
  esp_err_t err = nvs_open("airplay", NVS_READWRITE, &handle);
  if (err == ESP_OK) {
    const output_route_record_t record = {.version = 1, .auto_usb = enabled};
    err = nvs_set_blob(handle, "usb_route", &record, sizeof(record));
    if (err == ESP_OK)
      err = nvs_commit(handle);
    nvs_close(handle);
  }
  if (err == ESP_OK) {
    __atomic_store_n(&automatic, enabled, __ATOMIC_RELEASE);
    if (enabled && !previous)
      usb_host_output_retry();
  } else
    load_policy(); /* set may be durable even if commit reports an error. */
  xSemaphoreGive(config_lock);
  return err;
}
static bool update_locked(void) {
  uint64_t now = (uint64_t)esp_timer_get_time() / 1000;
  bool enabled = __atomic_load_n(&automatic, __ATOMIC_ACQUIRE);
  bool old_stopped =
      policy.usb ? usb_host_output_stopped() : bt_uart_output_quiet();
  bool gain_zero =
      !playback_active || __atomic_load_n(&applied_gain, __ATOMIC_ACQUIRE) == 0;
  bool changed =
      output_route_policy_step(&policy, enabled && usb_host_output_available(),
                               gain_zero, old_stopped, now);
  bool stop_old = policy.phase == ROUTE_STOP_OLD;
  /* Keep the old endpoint alive for its fade. On USB->BT, do not reopen
   * USB while waiting for its completed stop and drain guard. */
  bool request_usb =
      (policy.usb && policy.phase == ROUTE_FADE_OUT) ||
      (!(policy.usb && stop_old) && enabled && now >= policy.retry_ms);
  usb_host_output_set_active(request_usb);
  bt_uart_set_output_enabled(!policy.usb && !stop_old);
  __atomic_store_n(&active_usb, policy.usb, __ATOMIC_RELEASE);
  __atomic_store_n(&transitioning, policy.transitioning, __ATOMIC_RELEASE);
  return changed;
}
bool output_route_update(void) {
  if (!route_lock || !xSemaphoreTake(route_lock, pdMS_TO_TICKS(10)))
    return false;
  bool changed = update_locked();
  xSemaphoreGive(route_lock);
  return changed;
}
void output_route_set_playback_active(bool active) {
  if (!route_lock)
    return;
  xSemaphoreTake(route_lock, portMAX_DELAY);
  playback_active = active;
  if (!active)
    __atomic_store_n(&applied_gain, 0, __ATOMIC_RELEASE);
  xSemaphoreGive(route_lock);
}
void output_route_report_gain(int32_t gain_q15) {
  __atomic_store_n(&applied_gain, gain_q15, __ATOMIC_RELEASE);
}
bool output_route_is_usb(void) {
  return __atomic_load_n(&active_usb, __ATOMIC_ACQUIRE);
}
bool output_route_is_transitioning(void) {
  return __atomic_load_n(&transitioning, __ATOMIC_ACQUIRE);
}
uint32_t output_route_sample_rate(void) {
  return output_route_is_usb() ? usb_host_output_sample_rate() : 44100;
}
cJSON *output_route_get_status(void) {
  cJSON *json = cJSON_CreateObject();
  if (!json)
    return NULL;
  cJSON_AddBoolToObject(json, "auto_usb",
                        __atomic_load_n(&automatic, __ATOMIC_ACQUIRE));
  cJSON_AddStringToObject(json, "active_output",
                          output_route_is_usb() ? "usb" : "bluetooth");
  cJSON_AddBoolToObject(json, "transitioning", output_route_is_transitioning());
  cJSON *usb = usb_host_output_get_status();
  if (!usb) {
    cJSON_Delete(json);
    return NULL;
  }
  cJSON_AddItemToObject(json, "usb", usb);
  return json;
}
