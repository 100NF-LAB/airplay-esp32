/* Exercise the actual handler with fragmented transport and failing storage. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../main/network/hostname_api.c"

static const char *request;
static size_t available, consumed, chunk;
static unsigned inject_timeouts, writes, resets;
static esp_err_t write_result, status_result;
static char response[1024], response_status[64], submitted[256];
static hostname_status_t state;

int httpd_req_recv(httpd_req_t *req, char *buffer, size_t length) {
  (void)req;
  if (inject_timeouts) {
    --inject_timeouts;
    return HTTPD_SOCK_ERR_TIMEOUT;
  }
  if (length > chunk)
    length = chunk;
  if (length > available - consumed)
    length = available - consumed;
  memcpy(buffer, request + consumed, length);
  consumed += length;
  return (int)length;
}
esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *status) {
  (void)req;
  snprintf(response_status, sizeof(response_status), "%s", status);
  return ESP_OK;
}
esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *type) {
  (void)req;
  assert(strcmp(type, "application/json") == 0);
  return ESP_OK;
}
esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *key,
                             const char *value) {
  (void)req;
  assert(strcmp(key, "Cache-Control") == 0 && strcmp(value, "no-store") == 0);
  return ESP_OK;
}
esp_err_t httpd_resp_send(httpd_req_t *req, const char *body, ssize_t length) {
  (void)req;
  assert(length == HTTPD_RESP_USE_STRLEN);
  snprintf(response, sizeof(response), "%s", body);
  return ESP_OK;
}
esp_err_t httpd_resp_send_500(httpd_req_t *req) {
  return httpd_resp_set_status(req, "500 Internal Server Error");
}
const char *esp_err_to_name(esp_err_t err) {
  (void)err;
  return "TEST_STORAGE_ERROR";
}
esp_err_t hostname_set(const char *name) {
  ++writes;
  snprintf(submitted, sizeof(submitted), "%s", name);
  if (write_result == ESP_OK) {
    snprintf(state.configured_hostname, sizeof(state.configured_hostname), "%s",
             name);
    state.restart_required = true;
  }
  return write_result;
}
esp_err_t hostname_reset(void) {
  ++resets;
  if (write_result == ESP_OK) {
    strcpy(state.configured_hostname, state.default_hostname);
    state.restart_required = false;
  }
  return write_result;
}
esp_err_t hostname_get_status(hostname_status_t *out) {
  *out = state;
  return status_result;
}

static void begin(const char *body) {
  request = body;
  available = strlen(body);
  consumed = writes = resets = inject_timeouts = 0;
  chunk = 2;
  write_result = status_result = ESP_OK;
  response[0] = submitted[0] = '\0';
  strcpy(response_status, "200 OK");
  memset(&state, 0, sizeof(state));
  strcpy(state.default_hostname, "anyplay-cube-0ab0");
  strcpy(state.configured_hostname, state.default_hostname);
  strcpy(state.active_hostname, state.default_hostname);
  state.mdns_available = true;
}
static cJSON *execute(size_t declared, int status, int success) {
  httpd_req_t req = {.content_len = declared};
  hostname_api_post_handler(&req);
  assert(atoi(response_status) == status);
  cJSON *json = cJSON_Parse(response);
  assert(json && cJSON_IsTrue(cJSON_GetObjectItem(json, "success")) == success);
  return json;
}

int main(void) {
  begin("{\"hostname\":\"living-room\"}");
  inject_timeouts = 2;
  cJSON *json = execute(available, 200, 1);
  assert(writes == 1 && resets == 0 && consumed == available);
  assert(strcmp(submitted, "living-room") == 0);
  cJSON *access = cJSON_GetObjectItem(json, "network_access");
  assert(cJSON_IsTrue(cJSON_GetObjectItem(access, "restart_required")));
  assert(strcmp(cJSON_GetObjectItem(access, "active_hostname")->valuestring,
                "anyplay-cube-0ab0") == 0);
  cJSON_Delete(json);

  const char *invalid[] = {"{}",
                           "[]",
                           "null",
                           "{",
                           "{\"reset\":false}",
                           "{\"hostname\":123}",
                           "{\"Hostname\":\"x\"}",
                           "{\"reset\":true,\"hostname\":\"x\"}",
                           "{\"hostname\":\"x\",\"hostname\":\"y\"}",
                           "{\"hostname\":\"a\\u0000b\"}",
                           "{\"hostname\":\"x\"} trailing"};
  for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
    begin(invalid[i]);
    cJSON_Delete(execute(available, 400, 0));
    assert(writes == 0 && resets == 0);
  }
  begin("{\"hostname\":\"living-room\"}");
  cJSON_Delete(execute(available + 4, 400, 0));
  assert(writes == 0);
  begin("{\"reset\":true}");
  cJSON_Delete(execute(256, 400, 0));
  assert(consumed == 0 && resets == 0);
  begin("{\"reset\":true}");
  inject_timeouts = 3;
  cJSON_Delete(execute(available, 400, 0));
  assert(resets == 0);

  begin("{\"hostname\":\"living-room\"}");
  write_result = ESP_FAIL;
  cJSON_Delete(execute(available, 500, 0));
  assert(strcmp(state.configured_hostname, state.default_hostname) == 0);
  begin("{\"hostname\":\"-invalid\"}");
  write_result = ESP_ERR_INVALID_ARG;
  cJSON_Delete(execute(available, 400, 0));
  begin("{\"reset\":true}");
  cJSON_Delete(execute(available, 200, 1));
  assert(resets == 1 && writes == 0);
  begin("{\"reset\":true}");
  write_result = ESP_FAIL;
  cJSON_Delete(execute(available, 500, 0));
  begin("{\"hostname\":\"new-name\"}");
  status_result = ESP_FAIL;
  cJSON_Delete(execute(available, 500, 0));
  puts("Hostname API passed: fragmented/short bodies, validation, persistence "
       "failures and status.");
  return 0;
}
