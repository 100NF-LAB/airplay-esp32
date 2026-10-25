#include "name_follow_api.h"
#include "name_follow.h"
#include <stdlib.h>
#include <string.h>

static esp_err_t send_json(httpd_req_t *req, const char *status, cJSON *json) {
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

static esp_err_t send_error(httpd_req_t *req, const char *status,
                            const char *error) {
  cJSON *json = cJSON_CreateObject();
  if (json) {
    cJSON_AddBoolToObject(json, "success", false);
    cJSON_AddStringToObject(json, "error", error);
  }
  return send_json(req, status, json);
}

cJSON *name_follow_api_status(void) {
  name_follow_status_t status;
  if (name_follow_get_status(&status) != ESP_OK)
    return NULL;
  cJSON *json = cJSON_CreateObject();
  if (!json)
    return NULL;
  if (!cJSON_AddBoolToObject(json, "enabled", status.enabled) ||
      !cJSON_AddStringToObject(json, "name", status.name) ||
      !(status.speaker_name[0]
            ? cJSON_AddStringToObject(json, "speaker_name", status.speaker_name)
            : cJSON_AddNullToObject(json, "speaker_name")) ||
      !cJSON_AddBoolToObject(json, "connected", status.connected) ||
      !cJSON_AddBoolToObject(json, "synced", status.synced) ||
      !cJSON_AddBoolToObject(json, "advertised", status.advertised) ||
      !cJSON_AddBoolToObject(json, "sync_error", status.sync_error) ||
      !cJSON_AddBoolToObject(json, "restart_required", false)) {
    cJSON_Delete(json);
    return NULL;
  }
  return json;
}

esp_err_t name_follow_api_get_handler(httpd_req_t *req) {
  cJSON *json = name_follow_api_status();
  if (!json)
    return send_error(req, "500 Internal Server Error",
                      "Name settings unavailable");
  cJSON_AddBoolToObject(json, "success", true);
  return send_json(req, "200 OK", json);
}

esp_err_t name_follow_api_post_handler(httpd_req_t *req) {
  char body[128];
  if (!req->content_len || req->content_len >= sizeof(body)) {
    send_error(req, "400 Bad Request", "Invalid request length");
    return ESP_FAIL;
  }
  size_t received = 0;
  unsigned timeouts = 0;
  while (received < req->content_len) {
    int count =
        httpd_req_recv(req, body + received, req->content_len - received);
    if (count == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= 2)
      continue;
    if (count <= 0) {
      send_error(req, "400 Bad Request", "Incomplete request body");
      return ESP_FAIL;
    }
    received += (size_t)count;
  }
  body[received] = 0;
  if (memchr(body, 0, received) || strstr(body, "\\u0000"))
    return send_error(req, "400 Bad Request", "Invalid JSON");
  cJSON *json = cJSON_ParseWithLengthOpts(body, received + 1, NULL, true);
  const cJSON *enabled = cJSON_GetObjectItemCaseSensitive(json, "enabled");
  if (!cJSON_IsObject(json) || cJSON_GetArraySize(json) != 1 ||
      !cJSON_IsBool(enabled)) {
    cJSON_Delete(json);
    return send_error(req, "400 Bad Request", "Expected enabled boolean");
  }
  esp_err_t err = name_follow_set_enabled(cJSON_IsTrue(enabled));
  cJSON_Delete(json);
  if (err != ESP_OK)
    return send_error(req, "500 Internal Server Error", esp_err_to_name(err));
  return name_follow_api_get_handler(req);
}
