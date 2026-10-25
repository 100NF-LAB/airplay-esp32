#include "time_night_api.h"
#include "device_time.h"
#include "night_mode.h"
#include "cJSON.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static esp_err_t reply(httpd_req_t *req, const char *status, cJSON *json) {
  char *text = json ? cJSON_PrintUnformatted(json) : NULL;
  cJSON_Delete(json);
  if (!text) {
    httpd_resp_send_500(req);
    return ESP_ERR_NO_MEM;
  }
  httpd_resp_set_status(req, status);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  esp_err_t err = httpd_resp_send(req, text, HTTPD_RESP_USE_STRLEN);
  free(text);
  return err;
}
static esp_err_t error(httpd_req_t *req, const char *status, const char *code) {
  cJSON *json = cJSON_CreateObject();
  if (json) {
    cJSON_AddBoolToObject(json, "success", false);
    cJSON_AddStringToObject(json, "error", code);
  }
  return reply(req, status, json);
}
static cJSON *receive(httpd_req_t *req, bool empty_allowed) {
  char body[256];
  if (req->content_len == 0 && empty_allowed)
    return cJSON_CreateObject();
  if (!req->content_len || req->content_len >= sizeof(body))
    return NULL;
  size_t used = 0;
  unsigned timeouts = 0;
  while (used < req->content_len) {
    int count = httpd_req_recv(req, body + used, req->content_len - used);
    if (count == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= 2)
      continue;
    if (count <= 0)
      return NULL;
    used += (size_t)count;
  }
  body[used] = 0;
  if (memchr(body, 0, used) || strstr(body, "\\u0000"))
    return NULL;
  cJSON *json = cJSON_ParseWithLengthOpts(body, used + 1, NULL, true);
  if (!cJSON_IsObject(json)) {
    cJSON_Delete(json);
    return NULL;
  }
  return json;
}
static bool keys_valid(const cJSON *json, const char *const *keys,
                       size_t count) {
  if (!json)
    return false;
  unsigned seen = 0;
  const cJSON *item;
  cJSON_ArrayForEach(item, json) {
    size_t index;
    for (index = 0; index < count; ++index)
      if (!strcmp(item->string, keys[index]))
        break;
    if (index == count || (seen & (1u << index)))
      return false;
    seen |= 1u << index;
  }
  return true;
}
static cJSON *time_json(void) {
  device_time_status_t status;
  if (device_time_get_status(&status) != ESP_OK)
    return NULL;
  cJSON *root = cJSON_CreateObject(), *data = cJSON_CreateObject();
  if (!root || !data) {
    cJSON_Delete(root);
    cJSON_Delete(data);
    return NULL;
  }
  cJSON_AddBoolToObject(root, "success", true);
  cJSON_AddItemToObject(root, "time", data);
  if (status.timezone[0])
    cJSON_AddStringToObject(data, "timezone", status.timezone);
  else
    cJSON_AddNullToObject(data, "timezone");
  cJSON_AddStringToObject(data, "timezone_source", status.timezone_source);
  cJSON_AddBoolToObject(data, "trusted", status.trusted);
  cJSON_AddBoolToObject(data, "network_connected", status.network_connected);
  cJSON_AddBoolToObject(data, "syncing", status.syncing);
  if (status.trusted)
    cJSON_AddNumberToObject(data, "unix_time", (double)status.unix_time);
  else
    cJSON_AddNullToObject(data, "unix_time");
  if (status.local_time[0])
    cJSON_AddStringToObject(data, "local_time", status.local_time);
  else
    cJSON_AddNullToObject(data, "local_time");
  if (status.last_sync)
    cJSON_AddNumberToObject(data, "last_sync", (double)status.last_sync);
  else
    cJSON_AddNullToObject(data, "last_sync");
  if (status.last_error)
    cJSON_AddStringToObject(data, "last_error", status.last_error);
  else
    cJSON_AddNullToObject(data, "last_error");
  cJSON_AddStringToObject(data, "tzdb_version", device_time_tzdb_version());
  cJSON *list = cJSON_AddArrayToObject(data, "ntp_servers");
  for (size_t i = 0; i < 3; ++i)
    cJSON_AddItemToArray(list, cJSON_CreateString(device_time_ntp_server(i)));
  if (cJSON_GetArraySize(root) != 2 || cJSON_GetArraySize(data) != 11 ||
      cJSON_GetArraySize(list) != 3) {
    cJSON_Delete(root);
    return NULL;
  }
  return root;
}
esp_err_t time_api_get_handler(httpd_req_t *req) {
  cJSON *json = time_json();
  return json ? reply(req, "200 OK", json)
              : error(req, "500 Internal Server Error", "time_unavailable");
}
esp_err_t time_api_post_handler(httpd_req_t *req) {
  cJSON *json = receive(req, false);
  if (!json) {
    error(req, "400 Bad Request", "invalid_timezone_request");
    return ESP_FAIL;
  }
  const char *keys[] = {"timezone", "only_if_unset"};
  const cJSON *zone = cJSON_GetObjectItemCaseSensitive(json, "timezone");
  const cJSON *first = cJSON_GetObjectItemCaseSensitive(json, "only_if_unset");
  if (!keys_valid(json, keys, 2) || !cJSON_IsString(zone) ||
      (first && !cJSON_IsBool(first))) {
    cJSON_Delete(json);
    return error(req, "400 Bad Request", "invalid_timezone_request");
  }
  esp_err_t err =
      device_time_set_timezone(zone->valuestring, cJSON_IsTrue(first));
  cJSON_Delete(json);
  if (err != ESP_OK)
    return error(req,
                 err == ESP_ERR_INVALID_ARG ? "400 Bad Request"
                                            : "500 Internal Server Error",
                 err == ESP_ERR_INVALID_ARG ? "unknown_timezone"
                                            : "timezone_save_failed");
  night_mode_refresh();
  return time_api_get_handler(req);
}
esp_err_t time_api_sync_handler(httpd_req_t *req) {
  cJSON *json = receive(req, true);
  if (!json) {
    error(req, "400 Bad Request", "invalid_sync_request");
    return ESP_FAIL;
  }
  bool valid = json && cJSON_GetArraySize(json) == 0;
  cJSON_Delete(json);
  if (!valid)
    return error(req, "400 Bad Request", "invalid_sync_request");
  if (device_time_request_sync() != ESP_OK)
    return error(req, "503 Service Unavailable", "network_unavailable");
  json = time_json();
  return json ? reply(req, "202 Accepted", json)
              : error(req, "500 Internal Server Error", "time_unavailable");
}
esp_err_t time_api_zones_handler(httpd_req_t *req) {
  cJSON *root = cJSON_CreateObject();
  if (!root)
    return error(req, "500 Internal Server Error", "out_of_memory");
  cJSON_AddBoolToObject(root, "success", true);
  cJSON_AddStringToObject(root, "version", device_time_tzdb_version());
  cJSON *zones = cJSON_AddArrayToObject(root, "zones");
  if (!zones) {
    cJSON_Delete(root);
    return error(req, "500 Internal Server Error", "out_of_memory");
  }
  for (size_t i = 0; i < device_time_zone_count(); ++i) {
    cJSON *zone = cJSON_CreateString(device_time_zone_name(i));
    if (!zone || !cJSON_AddItemToArray(zones, zone)) {
      cJSON_Delete(zone);
      cJSON_Delete(root);
      return error(req, "500 Internal Server Error", "out_of_memory");
    }
  }
  if (cJSON_GetArraySize(root) != 3) {
    cJSON_Delete(root);
    return error(req, "500 Internal Server Error", "out_of_memory");
  }
  return reply(req, "200 OK", root);
}
esp_err_t night_api_get_handler(httpd_req_t *req) {
  night_mode_status_t status;
  if (night_mode_get_status(&status) != ESP_OK)
    return error(req, "500 Internal Server Error",
                 "night_settings_unavailable");
  cJSON *root = cJSON_CreateObject();
  cJSON *data = root ? cJSON_AddObjectToObject(root, "night") : NULL;
  if (!data) {
    cJSON_Delete(root);
    return error(req, "500 Internal Server Error", "out_of_memory");
  }
  cJSON_AddBoolToObject(root, "success", true);
  cJSON_AddBoolToObject(data, "enabled", status.config.enabled);
  char value[16]; /* validation limits HH:MM; allow the full promoted range */
  snprintf(value, sizeof(value), "%02u:%02u", status.config.start_minute / 60,
           status.config.start_minute % 60);
  cJSON_AddStringToObject(data, "start", value);
  snprintf(value, sizeof(value), "%02u:%02u", status.config.end_minute / 60,
           status.config.end_minute % 60);
  cJSON_AddStringToObject(data, "end", value);
  cJSON_AddNumberToObject(data, "volume_limit", status.config.volume_limit);
  cJSON_AddNumberToObject(data, "led_limit", status.config.led_limit);
  cJSON_AddBoolToObject(data, "active", status.active);
  cJSON_AddBoolToObject(data, "waiting_for_time", status.waiting_for_time);
  cJSON_AddNumberToObject(data, "effective_volume_limit",
                          status.effective_volume_limit);
  cJSON_AddNumberToObject(data, "effective_led_limit",
                          status.effective_led_limit);
  if (cJSON_GetArraySize(root) != 2 || cJSON_GetArraySize(data) != 9) {
    cJSON_Delete(root);
    return error(req, "500 Internal Server Error", "out_of_memory");
  }
  return reply(req, "200 OK", root);
}
static bool parse_minute(const cJSON *item, uint16_t *out) {
  if (!cJSON_IsString(item) || strlen(item->valuestring) != 5)
    return false;
  const char *s = item->valuestring;
  if (s[2] != ':' || s[0] < '0' || s[0] > '2' || s[1] < '0' || s[1] > '9' ||
      s[3] < '0' || s[3] > '5' || s[4] < '0' || s[4] > '9')
    return false;
  unsigned hour = (s[0] - '0') * 10 + s[1] - '0';
  if (hour > 23)
    return false;
  *out = hour * 60 + (s[3] - '0') * 10 + s[4] - '0';
  return true;
}
static bool parse_percent(const cJSON *item, uint8_t *out) {
  if (!cJSON_IsNumber(item) || !isfinite(item->valuedouble) ||
      item->valuedouble < 0 || item->valuedouble > 100 ||
      item->valuedouble != floor(item->valuedouble))
    return false;
  *out = (uint8_t)item->valuedouble;
  return true;
}
esp_err_t night_api_post_handler(httpd_req_t *req) {
  cJSON *json = receive(req, false);
  if (!json) {
    error(req, "400 Bad Request", "invalid_night_settings");
    return ESP_FAIL;
  }
  const char *keys[] = {"enabled", "start", "end", "volume_limit", "led_limit"};
  const cJSON *enabled = cJSON_GetObjectItemCaseSensitive(json, "enabled");
  night_mode_config_t config = {0};
  bool valid =
      keys_valid(json, keys, 5) && cJSON_GetArraySize(json) == 5 &&
      cJSON_IsBool(enabled) &&
      parse_minute(cJSON_GetObjectItemCaseSensitive(json, "start"),
                   &config.start_minute) &&
      parse_minute(cJSON_GetObjectItemCaseSensitive(json, "end"),
                   &config.end_minute) &&
      parse_percent(cJSON_GetObjectItemCaseSensitive(json, "volume_limit"),
                    &config.volume_limit) &&
      parse_percent(cJSON_GetObjectItemCaseSensitive(json, "led_limit"),
                    &config.led_limit);
  config.enabled = cJSON_IsTrue(enabled);
  cJSON_Delete(json);
  if (!valid || config.start_minute == config.end_minute)
    return error(req, "400 Bad Request", "invalid_night_settings");
  if (night_mode_set_config(&config) != ESP_OK)
    return error(req, "500 Internal Server Error", "night_save_failed");
  return night_api_get_handler(req);
}
