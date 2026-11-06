#include "factory_reset.h"
#include "bt_uart.h"
#include "led.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

esp_err_t cube_factory_reset(void) {
  led_recovery_set(LED_RECOVERY_ERASING);
  /* Confirm the full yellow frame actually reached the strip before erasing
   * either board. A failed/busy LED sender must not erase invisibly. */
  int64_t deadline = esp_timer_get_time() + 2000000;
  while (!led_recovery_visible(LED_RECOVERY_ERASING)) {
    if (esp_timer_get_time() >= deadline)
      return ESP_ERR_TIMEOUT;
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  uint32_t operation;
  esp_err_t err = bt_uart_submit("system.factory_reset", NULL, &operation);
  if (err != ESP_OK)
    return err;
  char id[16];
  snprintf(id, sizeof(id), "%lu", (unsigned long)operation);
  deadline = esp_timer_get_time() + 65000000;
  bool confirmed = false;
  while (esp_timer_get_time() < deadline) {
    cJSON *result = bt_uart_get_cache("operation", id);
    const cJSON *state = cJSON_GetObjectItemCaseSensitive(result, "state");
    bool done = cJSON_IsString(state) && !strcmp(state->valuestring, "done");
    bool failed =
        cJSON_IsString(state) && !strcmp(state->valuestring, "failed");
    cJSON_Delete(result);
    if (done) {
      confirmed = true;
      break;
    }
    if (failed) {
      bt_uart_recovery_cancel();
      return ESP_FAIL;
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
  if (!confirmed) {
    /* An uncertain remote erase must not silently clear only S3. */
    bt_uart_recovery_cancel();
    return ESP_ERR_TIMEOUT;
  }
  /* Stop background Wi-Fi/NVS writes before invalidating all open handles.
   * Erase the complete default NVS, including namespaces outside airplay.
   * Firmware, SPIFFS, hardware MAC and security eFuses are not configuration.
   */
  esp_wifi_stop();
  esp_wifi_deinit();
  err = nvs_flash_deinit();
  if (err == ESP_OK)
    err = nvs_flash_erase();
  if (err != ESP_OK)
    led_recovery_set(LED_RECOVERY_FAILED);
  /* Restart even on local erase failure: other tasks held invalid NVS handles.
   * Error indication remains visible before the recovery reboot. */
  vTaskDelay(pdMS_TO_TICKS(err == ESP_OK ? 100 : 2000));
  esp_restart();
  return err;
}
