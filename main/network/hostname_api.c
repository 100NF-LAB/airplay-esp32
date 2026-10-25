#include "hostname_api.h"

#include "hostname.h"
#include <stdlib.h>
#include <string.h>

static esp_err_t send_json(httpd_req_t *req, cJSON *json) {
  char *body = cJSON_PrintUnformatted(json);
  if (!body) {
    httpd_resp_send_500(req);
    return ESP_ERR_NO_MEM;
  }
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  esp_err_t err = httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
  free(body);
  return err;
}

static esp_err_t send_error(httpd_req_t *req, const char *status,
                            const char *message) {
  cJSON *json = cJSON_CreateObject();
  if (!json) {
    httpd_resp_send_500(req);
    return ESP_ERR_NO_MEM;
  }
  cJSON_AddBoolToObject(json, "success", false);
  cJSON_AddStringToObject(json, "error", message);
  httpd_resp_set_status(req, status);
  esp_err_t err = send_json(req, json);
  cJSON_Delete(json);
  return err;
}

esp_err_t hostname_api_add_status(cJSON *parent) {
  hostname_status_t status;
  esp_err_t err = hostname_get_status(&status);
  if (err != ESP_OK) {
    return err;
  }
  cJSON *access = cJSON_CreateObject();
  if (!access) {
    return ESP_ERR_NO_MEM;
  }
  if (!cJSON_AddStringToObject(access, "default_hostname",
                               status.default_hostname) ||
      !cJSON_AddStringToObject(access, "configured_hostname",
                               status.configured_hostname) ||
      !cJSON_AddStringToObject(access, "active_hostname",
                               status.active_hostname) ||
      !cJSON_AddBoolToObject(access, "restart_required",
                             status.restart_required) ||
      !cJSON_AddBoolToObject(access, "mdns_available", status.mdns_available) ||
      !cJSON_AddBoolToObject(access, "hostname_conflict",
                             status.hostname_conflict) ||
      !cJSON_AddItemToObject(parent, "network_access", access)) {
    cJSON_Delete(access);
    return ESP_ERR_NO_MEM;
  }
  return ESP_OK;
}

esp_err_t hostname_api_post_handler(httpd_req_t *req) {
  /* A bounded body also limits malformed/escaped JSON before any NVS write. */
  char body[256];
  if (req->content_len == 0 || req->content_len >= sizeof(body)) {
    send_error(req, "400 Bad Request", "Invalid request length");
    return ESP_FAIL; /* Close the connection if the body was not consumed. */
  }
  size_t received = 0;
  unsigned timeouts = 0;
  while (received < req->content_len) {
    int count =
        httpd_req_recv(req, body + received, req->content_len - received);
    if (count == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= 2) {
      continue;
    }
    if (count <= 0) {
      send_error(req, "400 Bad Request", "Incomplete request body");
      return ESP_FAIL;
    }
    received += (size_t)count;
  }
  body[received] = '\0';
  /* cJSON represents strings as C strings; reject embedded NUL rather than
   * silently accepting a shortened hostname or key. */
  if (memchr(body, '\0', received) || strstr(body, "\\u0000")) {
    return send_error(req, "400 Bad Request", "Invalid hostname");
  }
  cJSON *json = cJSON_ParseWithLengthOpts(body, received + 1, NULL, true);
  if (!cJSON_IsObject(json) || cJSON_GetArraySize(json) != 1) {
    cJSON_Delete(json);
    return send_error(req, "400 Bad Request",
                      "Expected hostname or reset, exclusively");
  }
  cJSON *name = cJSON_GetObjectItemCaseSensitive(json, "hostname");
  cJSON *reset = cJSON_GetObjectItemCaseSensitive(json, "reset");
  esp_err_t err;
  if (cJSON_IsString(name)) {
    err = hostname_set(name->valuestring);
  } else if (cJSON_IsTrue(reset)) {
    err = hostname_reset();
  } else {
    err = ESP_ERR_INVALID_ARG;
  }
  cJSON_Delete(json);
  if (err != ESP_OK) {
    return send_error(req,
                      err == ESP_ERR_INVALID_ARG ? "400 Bad Request"
                                                 : "500 Internal Server Error",
                      err == ESP_ERR_INVALID_ARG
                          ? "Use 1-31 letters, digits or hyphens; start and "
                            "end with a letter or digit"
                          : esp_err_to_name(err));
  }
  cJSON *response = cJSON_CreateObject();
  if (!response) {
    httpd_resp_send_500(req);
    return ESP_ERR_NO_MEM;
  }
  err = hostname_api_add_status(response);
  if (err == ESP_OK && cJSON_AddBoolToObject(response, "success", true)) {
    err = send_json(req, response);
  } else {
    err = send_error(req, "500 Internal Server Error",
                     "Cannot read hostname status");
  }
  cJSON_Delete(response);
  return err;
}
