#include "button.h"
#include "service_store.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "cJSON.h"
#include <stdlib.h>
#include <string.h>

static const char *const action_names[] = {
    "none",         "mute_toggle",   "play_pause",        "next_track",
    "prev_track",   "volume_up",     "volume_down",       "lights_toggle",
    "bt_reconnect", "bt_disconnect", "keep_awake_toggle", "restart"};
static SemaphoreHandle_t config_lock;
static bool loaded;
static uint32_t active_mapping = CUBE_BUTTON_MUTE | (CUBE_BUTTON_LIGHTS << 8) |
                                 (CUBE_BUTTON_RECONNECT << 16);
const char *cube_button_action_name(unsigned action) {
  return action < CUBE_BUTTON_ACTION_COUNT ? action_names[action] : NULL;
}
int cube_button_action_parse(const char *name) {
  if (name)
    for (unsigned i = 0; i < CUBE_BUTTON_ACTION_COUNT; ++i)
      if (!strcmp(name, action_names[i]))
        return (int)i;
  return -1;
}
static void publish(const uint8_t value[4]) {
  uint32_t packed =
      value[1] | ((uint32_t)value[2] << 8) | ((uint32_t)value[3] << 16);
  __atomic_store_n(&active_mapping, packed, __ATOMIC_RELEASE);
}
static esp_err_t load(void) {
  if (loaded)
    return ESP_OK;
  uint8_t value[] = {1, CUBE_BUTTON_MUTE, CUBE_BUTTON_LIGHTS,
                     CUBE_BUTTON_RECONNECT};
  esp_err_t err = service_store_read("cube_btn", value, sizeof(value));
  if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND)
    return err;
  if (value[0] != 1 || value[1] >= CUBE_BUTTON_ACTION_COUNT ||
      value[2] >= CUBE_BUTTON_ACTION_COUNT ||
      value[3] >= CUBE_BUTTON_ACTION_COUNT)
    return ESP_ERR_INVALID_STATE;
  publish(value);
  loaded = true;
  return ESP_OK;
}
esp_err_t cube_button_config_init(void) {
  if (!config_lock)
    config_lock = xSemaphoreCreateMutex();
  if (!config_lock)
    return ESP_ERR_NO_MEM;
  cube_button_mapping_t mapping;
  return cube_button_config_get(&mapping);
}
cube_button_mapping_t cube_button_config_snapshot(void) {
  uint32_t packed = __atomic_load_n(&active_mapping, __ATOMIC_ACQUIRE);
  return (cube_button_mapping_t){
      {packed & 255, (packed >> 8) & 255, (packed >> 16) & 255}};
}
esp_err_t cube_button_config_get(cube_button_mapping_t *mapping) {
  if (!mapping)
    return ESP_ERR_INVALID_ARG;
  if (!config_lock || !xSemaphoreTake(config_lock, pdMS_TO_TICKS(100)))
    return ESP_ERR_INVALID_STATE;
  esp_err_t err = load();
  if (err == ESP_OK)
    *mapping = cube_button_config_snapshot();
  xSemaphoreGive(config_lock);
  return err;
}
esp_err_t cube_button_config_set(const cube_button_mapping_t *mapping) {
  if (!mapping || mapping->action[0] >= CUBE_BUTTON_ACTION_COUNT ||
      mapping->action[1] >= CUBE_BUTTON_ACTION_COUNT ||
      mapping->action[2] >= CUBE_BUTTON_ACTION_COUNT)
    return ESP_ERR_INVALID_ARG;
  if (!config_lock || !xSemaphoreTake(config_lock, pdMS_TO_TICKS(100)))
    return ESP_ERR_INVALID_STATE;
  esp_err_t err = load();
  if (err == ESP_OK) {
    cube_button_mapping_t previous = cube_button_config_snapshot();
    if (memcmp(&previous, mapping, sizeof(previous))) {
      uint8_t value[] = {1, mapping->action[0], mapping->action[1],
                         mapping->action[2]};
      err = service_store_write("cube_btn", value, sizeof(value));
      if (err == ESP_OK)
        publish(value);
      else
        loaded = false; /* Re-read a possibly durable failed write. */
    }
  }
  xSemaphoreGive(config_lock);
  return err;
}
static esp_err_t reply(httpd_req_t *req, const char *status, cJSON *json) {
  char *body = json ? cJSON_PrintUnformatted(json) : NULL;
  cJSON_Delete(json);
  if (!body) {
    httpd_resp_send_500(req);
    return ESP_ERR_NO_MEM;
  }
  httpd_resp_set_status(req, status);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  esp_err_t err = httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
  free(body);
  return err;
}
static esp_err_t error(httpd_req_t *req, esp_err_t err) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "success", false);
  cJSON_AddStringToObject(json, "error", esp_err_to_name(err));
  return reply(req,
               err == ESP_ERR_INVALID_ARG ? "400 Bad Request"
                                          : "500 Internal Server Error",
               json);
}
esp_err_t cube_button_get_handler(httpd_req_t *req) {
  cube_button_mapping_t mapping;
  esp_err_t err = cube_button_config_get(&mapping);
  if (err != ESP_OK)
    return error(req, err);
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "success", true);
  cJSON_AddStringToObject(json, "single_click",
                          action_names[mapping.action[0]]);
  cJSON_AddStringToObject(json, "double_click",
                          action_names[mapping.action[1]]);
  cJSON_AddStringToObject(json, "long_press", action_names[mapping.action[2]]);
  return reply(req, "200 OK", json);
}
esp_err_t cube_button_post_handler(httpd_req_t *req) {
  char body[256];
  if (!req->content_len || req->content_len >= sizeof(body))
    return error(req, ESP_ERR_INVALID_ARG);
  size_t used = 0;
  unsigned timeouts = 0;
  while (used < req->content_len) {
    int n = httpd_req_recv(req, body + used, req->content_len - used);
    if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= 2)
      continue;
    if (n <= 0)
      return error(req, ESP_ERR_INVALID_ARG);
    used += (size_t)n;
  }
  body[used] = 0;
  cJSON *json = memchr(body, 0, used) || strstr(body, "\\u0000")
                    ? NULL
                    : cJSON_ParseWithLengthOpts(body, used + 1, NULL, true);
  bool valid = cJSON_IsObject(json) && cJSON_GetArraySize(json) > 0;
  cube_button_mapping_t mapping;
  esp_err_t err =
      valid ? cube_button_config_get(&mapping) : ESP_ERR_INVALID_ARG;
  unsigned seen = 0;
  const cJSON *item;
  if (err == ESP_OK)
    cJSON_ArrayForEach(item, json) {
      int index = !strcmp(item->string, "single_click")   ? 0
                  : !strcmp(item->string, "double_click") ? 1
                  : !strcmp(item->string, "long_press")   ? 2
                                                          : -1;
      int action = cJSON_IsString(item)
                       ? cube_button_action_parse(item->valuestring)
                       : -1;
      if (index < 0 || action < 0 || (seen & (1U << index))) {
        valid = false;
        break;
      }
      seen |= 1U << index;
      mapping.action[index] = action;
    }
  cJSON_Delete(json);
  if (err != ESP_OK)
    return error(req, err);
  if (!valid)
    return error(req, ESP_ERR_INVALID_ARG);
  err = cube_button_config_set(&mapping);
  return err == ESP_OK ? cube_button_get_handler(req) : error(req, err);
}
