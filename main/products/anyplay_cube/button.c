#include "button.h"
#include "bt_uart.h"
#include "calibration.h"
#include "factory_reset.h"
#include "dacp_client.h"
#include "playback_control.h"
#include "led.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "cube_button";
static QueueHandle_t actions;
static TaskHandle_t input_handle, action_handle;
static bool recovery_requested;

esp_err_t cube_button_dispatch(unsigned action, uint32_t *operation) {
  if (!operation || action >= CUBE_BUTTON_ACTION_COUNT)
    return ESP_ERR_INVALID_ARG;
  *operation = 0;
  if (action == CUBE_BUTTON_NONE)
    return ESP_OK;
  if (action != CUBE_BUTTON_LIGHTS)
    led_button_feedback();
  if (action >= CUBE_BUTTON_MUTE && action <= CUBE_BUTTON_VOLUME_DOWN) {
    if (playback_control_get_source() != PLAYBACK_SOURCE_AIRPLAY)
      return ESP_ERR_INVALID_STATE;
    if ((action == CUBE_BUTTON_NEXT || action == CUBE_BUTTON_PREV) &&
        !dacp_is_active())
      return ESP_ERR_NOT_SUPPORTED;
    switch (action) {
    case CUBE_BUTTON_MUTE:
      playback_control_toggle_mute();
      break;
    case CUBE_BUTTON_PLAY_PAUSE:
      playback_control_play_pause();
      break;
    case CUBE_BUTTON_NEXT:
      playback_control_next();
      break;
    case CUBE_BUTTON_PREV:
      playback_control_prev();
      break;
    case CUBE_BUTTON_VOLUME_UP:
      playback_control_volume_up();
      break;
    case CUBE_BUTTON_VOLUME_DOWN:
      playback_control_volume_down();
      break;
    default:
      break;
    }
    return ESP_OK;
  }
  if (action == CUBE_BUTTON_LIGHTS) {
    led_toggle_lights();
    return ESP_OK;
  }
  if (action == CUBE_BUTTON_RESTART) {
    /* Let the acknowledgement finish; the input task keeps sampling. */
    vTaskDelay(pdMS_TO_TICKS(550));
    esp_restart();
    return ESP_OK;
  }
  if (cube_calibration_active())
    return ESP_ERR_INVALID_STATE;
  const char *command = action == CUBE_BUTTON_RECONNECT ? "reconnect_last"
                        : action == CUBE_BUTTON_DISCONNECT
                            ? "bt.disconnect"
                            : "keep_awake.toggle";
  return bt_uart_submit(command, NULL, operation);
}
static void action_task(void *arg) {
  (void)arg;
  cube_button_event_t event;
  for (;;) {
    if (__atomic_load_n(&recovery_requested, __ATOMIC_ACQUIRE)) {
      while (xQueueReceive(actions, &event, 0) == pdTRUE) {
      }
      esp_err_t err = cube_factory_reset();
      ESP_LOGE(TAG, "Factory reset failed: %s", esp_err_to_name(err));
      led_recovery_set(LED_RECOVERY_FAILED);
      vTaskDelay(pdMS_TO_TICKS(2000));
      led_recovery_set(LED_RECOVERY_OFF);
      __atomic_store_n(&recovery_requested, false, __ATOMIC_RELEASE);
    }
    if (xQueueReceive(actions, &event, pdMS_TO_TICKS(50)) == pdTRUE) {
      uint32_t operation;
      esp_err_t err = cube_button_dispatch(event.action, &operation);
      if (err == ESP_OK)
        ESP_LOGI(TAG, "Gesture %u: %s, operation %lu", event.gesture,
                 cube_button_action_name(event.action),
                 (unsigned long)operation);
      else
        ESP_LOGW(TAG, "Gesture %u: %s failed: %s", event.gesture,
                 cube_button_action_name(event.action), esp_err_to_name(err));
    }
    cube_button_mapping_t mapping;
    cube_button_config_get(
        &mapping); /* Retry a failed NVS load outside sampling. */
  }
}
static void input_task(void *arg) {
  (void)arg;
  cube_button_gesture_t state = {0};
  TickType_t tick = xTaskGetTickCount();
  for (;;) {
    cube_button_mapping_t mapping = cube_button_config_snapshot();
    cube_button_event_t event;
    bool emitted = cube_button_sample(&state, gpio_get_level(GPIO_NUM_0) == 0,
                                      (uint64_t)esp_timer_get_time() / 1000,
                                      &mapping, &event);
    if (emitted && event.action == CUBE_BUTTON_FACTORY_RESET) {
      /* Recovery has a dedicated latch, so a full normal-action queue cannot
       * discard it. The existing action task performs all slow work. */
      led_recovery_set(LED_RECOVERY_ERASING);
      __atomic_store_n(&recovery_requested, true, __ATOMIC_RELEASE);
    } else if (!__atomic_load_n(&recovery_requested, __ATOMIC_ACQUIRE)) {
      led_recovery_set(state.reset_warning ? LED_RECOVERY_WARNING
                                           : LED_RECOVERY_OFF);
      if (emitted && xQueueSend(actions, &event, 0) != pdTRUE)
        ESP_LOGW(TAG, "Action queue full; gesture discarded");
    }
    vTaskDelayUntil(&tick, pdMS_TO_TICKS(10));
  }
}
esp_err_t cube_button_init(void) {
  if (input_handle)
    return ESP_OK;
  esp_err_t err = cube_button_config_init();
  if (err != ESP_OK)
    ESP_LOGW(TAG, "Using button defaults until settings recover: %s",
             esp_err_to_name(err));
  gpio_config_t config = {.pin_bit_mask = 1ULL << GPIO_NUM_0,
                          .mode = GPIO_MODE_INPUT,
                          .pull_up_en = GPIO_PULLUP_ENABLE,
                          .pull_down_en = GPIO_PULLDOWN_DISABLE,
                          .intr_type = GPIO_INTR_DISABLE};
  err = gpio_config(&config);
  if (err != ESP_OK)
    return err;
  actions = xQueueCreate(8, sizeof(cube_button_event_t));
  if (!actions)
    return ESP_ERR_NO_MEM;
  if (xTaskCreate(action_task, "cube_btn_act", 4096, NULL, 3, &action_handle) !=
      pdPASS) {
    vQueueDelete(actions);
    actions = NULL;
    return ESP_ERR_NO_MEM;
  }
  if (xTaskCreate(input_task, "cube_btn", 2048, NULL, 3, &input_handle) !=
      pdPASS) {
    vTaskDelete(action_handle);
    action_handle = NULL;
    vQueueDelete(actions);
    actions = NULL;
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}
