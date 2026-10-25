#include "output_route_api.h"
#include "output_route.h"
#include <stdlib.h>
#include <string.h>

static esp_err_t reply(httpd_req_t *req, bool success, const char *error) {
  cJSON *json = cJSON_CreateObject();
  if (!json)
    return httpd_resp_send_500(req);
  cJSON_AddBoolToObject(json, "success", success);
  if (error)
    cJSON_AddStringToObject(json, "error", error);
  if (success) {
    cJSON *output = output_route_get_status();
    if (!output) {
      cJSON_Delete(json);
      return httpd_resp_send_500(req);
    }
    cJSON_AddItemToObject(json, "output", output);
  }
  char *body = cJSON_PrintUnformatted(json);
  cJSON_Delete(json);
  if (!body)
    return httpd_resp_send_500(req);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  esp_err_t err = httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
  free(body);
  return err;
}
esp_err_t output_route_api_get_handler(httpd_req_t *req) {
  return reply(req, true, NULL);
}
esp_err_t output_route_api_post_handler(httpd_req_t *req) {
  char body[96];
  if (!req->content_len || req->content_len >= sizeof(body)) {
    httpd_resp_set_status(req, "400 Bad Request");
    reply(req, false, "Invalid request length");
    return ESP_FAIL;
  }
  size_t received = 0;
  unsigned timeouts = 0;
  while (received < req->content_len) {
    int n = httpd_req_recv(req, body + received, req->content_len - received);
    if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= 2)
      continue;
    if (n <= 0) {
      httpd_resp_set_status(req, "400 Bad Request");
      reply(req, false, "Incomplete request body");
      return ESP_FAIL;
    }
    received += n;
  }
  body[received] = 0;
  cJSON *json = memchr(body, 0, received) || strstr(body, "\\u0000")
                    ? NULL
                    : cJSON_ParseWithLengthOpts(body, received + 1, NULL, true);
  const cJSON *value = cJSON_GetObjectItemCaseSensitive(json, "auto_usb");
  if (!cJSON_IsObject(json) || cJSON_GetArraySize(json) != 1 ||
      !cJSON_IsBool(value)) {
    cJSON_Delete(json);
    httpd_resp_set_status(req, "400 Bad Request");
    return reply(req, false, "Expected auto_usb boolean");
  }
  esp_err_t err = output_route_set_auto(cJSON_IsTrue(value));
  cJSON_Delete(json);
  if (err != ESP_OK) {
    httpd_resp_set_status(req, "500 Internal Server Error");
    return reply(req, false, esp_err_to_name(err));
  }
  return reply(req, true, NULL);
}
