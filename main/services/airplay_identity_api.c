#include "airplay_identity_api.h"
#include "airplay_identity.h"
#include "cJSON.h"
#include "sdkconfig.h"
#include <stdlib.h>
#include <string.h>

static esp_err_t send_identity_json(httpd_req_t *req, const char *status,
                                    cJSON *json) {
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

static esp_err_t identity_error(httpd_req_t *req, const char *status,
                                const char *error) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "success", false);
  cJSON_AddStringToObject(json, "error", error);
  return send_identity_json(req, status, json);
}

esp_err_t airplay_identity_api_get_handler(httpd_req_t *req) {
  airplay_identity_status_t status;
  esp_err_t err = airplay_identity_get_status(&status);
  if (err != ESP_OK)
    return identity_error(req, "500 Internal Server Error",
                          esp_err_to_name(err));
  cJSON *json = cJSON_CreateObject();
  if (!json)
    return ESP_ERR_NO_MEM;
  cJSON_AddBoolToObject(json, "success", true);
  cJSON_AddStringToObject(json, "icon", status.icon);
  cJSON_AddStringToObject(json, "model", status.model);
  cJSON_AddStringToObject(json, "name", status.name);
  cJSON_AddBoolToObject(json, "advertised", status.advertised);
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  cJSON_AddBoolToObject(json, "disconnected_warning",
                        status.disconnected_warning);
  cJSON_AddBoolToObject(json, "battery_warning", status.battery_warning);
  cJSON_AddStringToObject(json, "battery_warning_level",
                          status.battery_critical_only ? "critical"
                                                       : "warning");
#endif
  return send_identity_json(req, "200 OK", json);
}

esp_err_t airplay_identity_api_post_handler(httpd_req_t *req) {
  char body[384];
  if (!req->content_len || req->content_len >= sizeof(body))
    return identity_error(req, "400 Bad Request", "Invalid request length");
  size_t received = 0;
  unsigned timeouts = 0;
  while (received < req->content_len) {
    int count =
        httpd_req_recv(req, body + received, req->content_len - received);
    if (count == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= 2)
      continue;
    if (count <= 0)
      return identity_error(req, "400 Bad Request", "Incomplete request body");
    received += (size_t)count;
  }
  body[received] = 0;
  cJSON *json = memchr(body, 0, received) || strstr(body, "\\u0000")
                    ? NULL
                    : cJSON_ParseWithLengthOpts(body, received + 1, NULL, true);
  bool valid = cJSON_IsObject(json) && cJSON_GetArraySize(json) > 0;
  if (!valid) {
    cJSON_Delete(json);
    return identity_error(req, "400 Bad Request", "Expected settings object");
  }
  const cJSON *icon = NULL, *disconnected = NULL, *battery = NULL,
              *level = NULL;
  const cJSON *item;
  cJSON_ArrayForEach(item, json) {
    if (!strcmp(item->string, "icon") && !icon && cJSON_IsString(item))
      icon = item;
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
    else if (!strcmp(item->string, "disconnected_warning") && !disconnected &&
             cJSON_IsBool(item))
      disconnected = item;
    else if (!strcmp(item->string, "battery_warning") && !battery &&
             cJSON_IsBool(item))
      battery = item;
    else if (!strcmp(item->string, "battery_warning_level") && !level &&
             cJSON_IsString(item) &&
             (!strcmp(item->valuestring, "warning") ||
              !strcmp(item->valuestring, "critical")))
      level = item;
#endif
    else
      valid = false;
  }
  if (!valid) {
    cJSON_Delete(json);
    return identity_error(req, "400 Bad Request", "Invalid AirPlay settings");
  }
  bool disconnected_value = cJSON_IsTrue(disconnected);
  bool battery_value = cJSON_IsTrue(battery);
  bool critical_value = level && !strcmp(level->valuestring, "critical");
  esp_err_t err = airplay_identity_set(
      icon ? icon->valuestring : NULL,
      disconnected ? &disconnected_value : NULL,
      battery ? &battery_value : NULL, level ? &critical_value : NULL);
  cJSON_Delete(json);
  if (err != ESP_OK)
    return identity_error(req,
                          err == ESP_ERR_INVALID_ARG
                              ? "400 Bad Request"
                              : "500 Internal Server Error",
                          esp_err_to_name(err));
  return airplay_identity_api_get_handler(req);
}
