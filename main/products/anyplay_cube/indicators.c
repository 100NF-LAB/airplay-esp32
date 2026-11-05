#include "indicators.h"
#include "bt_uart.h"
#include "esp_wifi.h"
#include "settings.h"
#include "wifi.h"
#include <string.h>

static bool boot_complete, mic_active;

void cube_indicators_set_boot_complete(void) {
  __atomic_store_n(&boot_complete, true, __ATOMIC_RELAXED);
}

void cube_indicators_set_mic_active(bool active) {
  __atomic_store_n(&mic_active, active, __ATOMIC_RELAXED);
}

void cube_indicators_snapshot(cube_indicator_state_t *s) {
  *s = (cube_indicator_state_t){0};
  s->boot_complete = __atomic_load_n(&boot_complete, __ATOMIC_RELAXED);
  s->mic_active = __atomic_load_n(&mic_active, __ATOMIC_RELAXED);
  wifi_mode_t mode = WIFI_MODE_NULL;
  if (esp_wifi_get_mode(&mode) == ESP_OK && mode != WIFI_MODE_NULL) {
    if (wifi_is_connected()) {
      s->wifi = CUBE_LINK_CONNECTED;
      wifi_ap_record_t ap;
      if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        s->wifi_quality_valid = true;
        s->wifi_rssi = ap.rssi;
      }
    } else {
      s->wifi =
          wifi_is_setup_mode() ? CUBE_LINK_SEARCHING : CUBE_LINK_CONNECTING;
    }
  }
  cJSON *status = bt_uart_get_cache("status", NULL);
  if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(status, "online"))) {
    const cJSON *summary = cJSON_GetObjectItemCaseSensitive(status, "summary");
    const cJSON *state = cJSON_GetObjectItemCaseSensitive(summary, "bt_state");
    if (cJSON_IsString(state) && !strcmp(state->valuestring, "connected"))
      s->bt = CUBE_LINK_CONNECTED;
    else if (cJSON_IsString(state) && !strcmp(state->valuestring, "connecting"))
      s->bt = CUBE_LINK_CONNECTING;
    else if (cJSON_IsTrue(
                 cJSON_GetObjectItemCaseSensitive(summary, "discovering")))
      s->bt = CUBE_LINK_SEARCHING;
    const cJSON *link = cJSON_GetObjectItemCaseSensitive(status, "link");
    const cJSON *delta = cJSON_GetObjectItemCaseSensitive(link, "rssi_delta");
    const cJSON *age = cJSON_GetObjectItemCaseSensitive(link, "rssi_age_ms");
    if (cJSON_IsNumber(delta) && cJSON_IsNumber(age) && age->valuedouble >= 0 &&
        age->valuedouble <= 15000) {
      s->bt_quality_valid = true;
      s->bt_rssi_delta = delta->valueint;
    }
    /* Cache-only read queues a refresh in the UART worker, never waits on BT.
     */
    if (s->bt == CUBE_LINK_CONNECTED) {
      cJSON *link_cache = bt_uart_get_cache("diagnostics", "link");
      cJSON_Delete(link_cache);
    }
  }
  cJSON_Delete(status);
}
