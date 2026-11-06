#define CONFIG_PRODUCT_ANYPLAY_CUBE 1
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../main/products/anyplay_cube/factory_reset.c"

static int64_t now;
static unsigned stage, erased, restarted, cancelled, submitted;
static int failure;
static led_recovery_t mode;
void led_recovery_set(led_recovery_t value) {
  mode = value;
}
bool led_recovery_visible(led_recovery_t value) {
  return failure != 1 && now >= 30000 && mode == value;
}
int64_t esp_timer_get_time(void) {
  return now;
}
void vTaskDelay(TickType_t ticks) {
  now += (int64_t)ticks * 1000;
}
esp_err_t bt_uart_submit(const char *cmd, const cJSON *args, uint32_t *id) {
  assert(!strcmp(cmd, "system.factory_reset") && !args);
  assert(now >= 30000 && mode == LED_RECOVERY_ERASING);
  ++submitted;
  *id = 7;
  return failure == 2 ? ESP_ERR_NOT_SUPPORTED : ESP_OK;
}
cJSON *bt_uart_get_cache(const char *kind, const char *key) {
  assert(!strcmp(kind, "operation") && !strcmp(key, "7"));
  cJSON *result = cJSON_CreateObject();
  const char *state = failure == 3   ? "failed"
                      : failure == 4 ? "accepted"
                                     : "done";
  cJSON_AddStringToObject(result, "state", state);
  return result;
}
void bt_uart_recovery_cancel(void) {
  ++cancelled;
}
esp_err_t esp_wifi_stop(void) {
  assert(stage++ == 0);
  return ESP_OK;
}
esp_err_t esp_wifi_deinit(void) {
  assert(stage++ == 1);
  return ESP_OK;
}
esp_err_t nvs_flash_deinit(void) {
  assert(stage++ == 2);
  return failure == 5 ? ESP_FAIL : ESP_OK;
}
esp_err_t nvs_flash_erase(void) {
  assert(stage++ == 3);
  ++erased;
  return failure == 6 ? ESP_FAIL : ESP_OK;
}
void esp_restart(void) {
  ++restarted;
}
int main(void) {
  for (failure = 0; failure <= 6; ++failure) {
    now = stage = erased = restarted = cancelled = submitted = 0;
    esp_err_t err = cube_factory_reset();
    assert((err == ESP_OK) == !failure);
    if (failure >= 1 && failure <= 4) {
      assert(!erased && !restarted && stage == 0);
      assert(cancelled == (failure == 3 || failure == 4));
    } else {
      assert(restarted == 1 && erased == (failure != 5));
      assert(mode == (failure ? LED_RECOVERY_FAILED : LED_RECOVERY_ERASING));
    }
    assert(submitted == (failure != 1));
  }
  puts("Cube recovery: yellow frame before effects, remote confirmation, "
       "timeouts, full NVS erase ordering and terminal failures passed");
  return 0;
}
