#include "night_mode.h"
#include "device_time.h"
#include "service_store.h"
#include "led.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <string.h>

static SemaphoreHandle_t night_lock;
static bool night_loaded;
static night_mode_status_t night_state = {.config = {.start_minute = 22 * 60,
                                                     .end_minute = 7 * 60,
                                                     .volume_limit = 60,
                                                     .led_limit = 20}};
static uint8_t volume_hold = 100;
static uint8_t published_volume = 100, published_led = 100;

static bool valid_config(const night_mode_config_t *c) {
  return c && c->start_minute < 1440 && c->end_minute < 1440 &&
         c->start_minute != c->end_minute && c->volume_limit <= 100 &&
         c->led_limit <= 100;
}
bool night_mode_in_window(unsigned minute, unsigned start, unsigned end) {
  if (minute >= 1440 || start >= 1440 || end >= 1440 || start == end)
    return false;
  return start < end ? minute >= start && minute < end
                     : minute >= start || minute < end;
}
static esp_err_t load_night(void) {
  if (night_loaded)
    return ESP_OK;
  uint8_t data[8];
  esp_err_t err = service_store_read("night_mode", data, sizeof(data));
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    night_state.config = (night_mode_config_t){false, 22 * 60, 7 * 60, 60, 20};
  } else {
    if (err != ESP_OK)
      return err;
    night_mode_config_t config = {data[1] != 0, data[2] | (data[3] << 8),
                                  data[4] | (data[5] << 8), data[6], data[7]};
    if (data[0] != 1 || data[1] > 1 || !valid_config(&config))
      return ESP_ERR_INVALID_STATE;
    night_state.config = config;
  }
  night_loaded = true;
  return ESP_OK;
}
void night_mode_refresh(void) {
  if (!night_lock || !xSemaphoreTake(night_lock, pdMS_TO_TICKS(100)))
    return;
  if (load_night() != ESP_OK) {
    xSemaphoreGive(night_lock);
    return;
  }
  unsigned minute = 0;
  bool valid = device_time_local_minute(&minute);
  bool active = night_state.config.enabled && valid &&
                night_mode_in_window(minute, night_state.config.start_minute,
                                     night_state.config.end_minute);
  if (night_state.active && !active && published_volume < volume_hold)
    volume_hold = published_volume;
  night_state.active = active;
  night_state.waiting_for_time = night_state.config.enabled && !valid;
  uint8_t volume = active ? night_state.config.volume_limit : 100;
  if (volume > volume_hold)
    volume = volume_hold;
  uint8_t led = active ? night_state.config.led_limit : 100;
  __atomic_store_n(&published_volume, volume, __ATOMIC_RELEASE);
  bool led_changed = led != published_led;
  __atomic_store_n(&published_led, led, __ATOMIC_RELEASE);
  night_state.effective_volume_limit = volume;
  night_state.effective_led_limit = led;
  xSemaphoreGive(night_lock);
  if (led_changed)
    led_set_runtime_limit_percent(led);
}
static void night_task(void *unused) {
  (void)unused;
  for (;;) {
    night_mode_refresh();
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}
esp_err_t night_mode_init(void) {
  if (night_lock)
    return ESP_OK;
  night_lock = xSemaphoreCreateMutex();
  if (!night_lock)
    return ESP_ERR_NO_MEM;
  if (xTaskCreate(night_task, "night-mode", 4096, NULL, 2, NULL) != pdPASS) {
    vSemaphoreDelete(night_lock);
    night_lock = NULL;
    return ESP_ERR_NO_MEM;
  }
  night_mode_refresh();
  return ESP_OK;
}
esp_err_t night_mode_get_status(night_mode_status_t *out) {
  if (!out)
    return ESP_ERR_INVALID_ARG;
  night_mode_refresh();
  if (!night_lock || !xSemaphoreTake(night_lock, pdMS_TO_TICKS(100)))
    return ESP_ERR_INVALID_STATE;
  esp_err_t err = load_night();
  if (err == ESP_OK)
    *out = night_state;
  xSemaphoreGive(night_lock);
  return err;
}
esp_err_t night_mode_set_config(const night_mode_config_t *config) {
  if (!valid_config(config))
    return ESP_ERR_INVALID_ARG;
  if (!night_lock || !xSemaphoreTake(night_lock, pdMS_TO_TICKS(100)))
    return ESP_ERR_INVALID_STATE;
  uint8_t data[8] = {1,
                     config->enabled,
                     config->start_minute & 255,
                     config->start_minute >> 8,
                     config->end_minute & 255,
                     config->end_minute >> 8,
                     config->volume_limit,
                     config->led_limit};
  esp_err_t err = service_store_write("night_mode", data, sizeof(data));
  night_loaded = false;
  xSemaphoreGive(night_lock);
  night_mode_refresh();
  return err;
}
void night_mode_user_volume_changed(void) {
  if (!night_lock || !xSemaphoreTake(night_lock, pdMS_TO_TICKS(100)))
    return;
  volume_hold = 100;
  xSemaphoreGive(night_lock);
  night_mode_refresh();
}
uint8_t night_mode_volume_limit_percent(void) {
  return __atomic_load_n(&published_volume, __ATOMIC_ACQUIRE);
}
uint8_t night_mode_led_limit_percent(void) {
  return __atomic_load_n(&published_led, __ATOMIC_ACQUIRE);
}
int32_t night_mode_limit_q15(int32_t requested) {
  uint32_t percent = night_mode_volume_limit_percent();
  int32_t maximum = (int32_t)(percent * percent * 32768u / 10000u);
  return requested < 0 ? 0 : requested > maximum ? maximum : requested;
}
uint8_t night_mode_limit_steps(uint8_t requested, uint8_t maximum) {
  uint8_t cap = night_mode_volume_limit_percent() * maximum / 100u;
  return requested > cap ? cap : requested;
}
