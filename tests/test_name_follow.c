/* Actual policy and HTTP code, with deterministic NVS and announcement I/O. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../main/products/anyplay_cube/name_follow.c"
#include "../main/products/anyplay_cube/name_follow_api.c"

static char stored_name[65], advertised_name[65];
static bool stored_follow;
static unsigned commits, advertisements, writes_in_handle;
static int storage_error, announce_error;
static uint64_t clock_ms;
static const char *request;
static size_t available, consumed, chunk;
static unsigned timeouts;
static char response[1024], response_status[64];

int64_t esp_timer_get_time(void) {
  return (int64_t)clock_ms * 1000;
}
void vTaskDelay(TickType_t ticks) {
  clock_ms += ticks;
}
const char *esp_err_to_name(esp_err_t err) {
  (void)err;
  return "STORAGE_ERROR";
}
esp_err_t nvs_open(const char *space, nvs_open_mode_t mode,
                   nvs_handle_t *handle) {
  assert(!strcmp(space, "airplay"));
  *handle = 1;
  if (mode == NVS_READWRITE)
    writes_in_handle = 0;
  return storage_error == 1 ? ESP_FAIL : ESP_OK;
}
void nvs_close(nvs_handle_t handle) {
  (void)handle;
}
esp_err_t nvs_get_str(nvs_handle_t h, const char *key, char *value,
                      size_t *length) {
  (void)h;
  assert(!strcmp(key, "device_name"));
  if (!stored_name[0])
    return ESP_ERR_NVS_NOT_FOUND;
  assert(*length >= strlen(stored_name) + 1);
  strcpy(value, stored_name);
  *length = strlen(value) + 1;
  return ESP_OK;
}
esp_err_t nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *value) {
  (void)h;
  assert(!strcmp(key, "name_follow"));
  *value = stored_follow;
  return ESP_OK;
}
esp_err_t nvs_set_u8(nvs_handle_t h, const char *key, uint8_t value) {
  (void)h;
  assert(!strcmp(key, "name_follow"));
  assert(++writes_in_handle == 1);
  if (storage_error == 2)
    return ESP_FAIL;
  stored_follow = value;
  return ESP_OK;
}
esp_err_t nvs_set_str(nvs_handle_t h, const char *key, const char *value) {
  (void)h;
  assert(!strcmp(key, "device_name"));
  assert(++writes_in_handle == 1);
  if (storage_error == 2)
    return ESP_FAIL;
  strcpy(stored_name, value);
  return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h) {
  (void)h;
  ++commits;
  if (storage_error == 3)
    return ESP_FAIL;
  return ESP_OK;
}
void airplay_identity_name_changed(void) {
  advertised_name[0] = 0;
}
bool airplay_identity_is_advertised(void) {
  return advertised_name[0] && !strcmp(advertised_name, state.name);
}
static void follow_and_identity_step(void) {
  process_pending();
  if (announce_error || state.sync_error)
    return;
  if (strcmp(advertised_name, state.name)) {
    ++advertisements;
    strcpy(advertised_name, state.name);
  }
}
int httpd_req_recv(httpd_req_t *req, char *buffer, size_t length) {
  (void)req;
  if (timeouts) {
    --timeouts;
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
  strcpy(response_status, status);
  return ESP_OK;
}
esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *type) {
  (void)req;
  assert(!strcmp(type, "application/json"));
  return ESP_OK;
}
esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *key,
                             const char *value) {
  (void)req;
  assert(!strcmp(key, "Cache-Control") && !strcmp(value, "no-store"));
  return ESP_OK;
}
esp_err_t httpd_resp_send(httpd_req_t *req, const char *body, ssize_t length) {
  (void)req;
  assert(length == HTTPD_RESP_USE_STRLEN);
  strcpy(response, body);
  return ESP_OK;
}
esp_err_t httpd_resp_send_500(httpd_req_t *req) {
  return httpd_resp_set_status(req, "500 Internal Server Error");
}
static void reset(void) {
  memset(&state, 0, sizeof(state));
  loaded = false;
  peer_address[0] = 0;
  retry_at = 0;
  stored_name[0] = advertised_name[0] = 0;
  stored_follow = false;
  commits = advertisements = 0;
  storage_error = announce_error = 0;
  clock_ms = 1000;
}
static name_follow_status_t status(void) {
  name_follow_status_t out;
  assert(name_follow_get_status(&out) == ESP_OK);
  return out;
}
static void request_body(const char *body, size_t declared, int code) {
  request = body;
  available = strlen(body);
  consumed = 0;
  chunk = 1;
  response[0] = 0;
  strcpy(response_status, "200 OK");
  httpd_req_t req = {.content_len = declared};
  name_follow_api_post_handler(&req);
  assert(atoi(response_status) == code);
  cJSON *reply = cJSON_Parse(response);
  assert(reply);
  assert(cJSON_IsTrue(cJSON_GetObjectItem(reply, "success")) == (code == 200));
  cJSON_Delete(reply);
}
int main(void) {
  assert(name_follow_init() == ESP_OK);
  reset();
  assert(!status().enabled && !strcmp(status().name, "ANYPLAY Cube"));
  name_follow_peer_update(true, "AA:BB:CC:DD:EE:01", "JBL Kitchen");
  follow_and_identity_step();
  assert(!strcmp(status().name, "ANYPLAY Cube") && commits == 0);
  assert(name_follow_set_enabled(true) == ESP_OK);
  assert(commits == 1 && stored_follow && !stored_name[0]);
  assert(!status().synced);
  follow_and_identity_step();
  assert(status().synced && status().advertised &&
         !strcmp(advertised_name, "JBL Kitchen"));
  for (int i = 0; i < 10; i++) {
    name_follow_peer_update(true, "AA:BB:CC:DD:EE:01", "JBL Kitchen");
    follow_and_identity_step();
  }
  assert(commits == 2);
  assert(name_follow_set_manual_name("Manual") == ESP_ERR_INVALID_STATE);
  assert(name_follow_set_enabled(false) == ESP_OK);
  assert(!strcmp(status().name, "JBL Kitchen"));
  assert(name_follow_set_manual_name("Manual") == ESP_OK);
  follow_and_identity_step();
  assert(!strcmp(advertised_name, "Manual"));
  name_follow_peer_update(false, "", "");
  assert(!status().connected && !status().speaker_name[0]);
  assert(name_follow_set_enabled(true) == ESP_OK);
  name_follow_peer_update(true, "AA:BB:CC:DD:EE:02", "AA:BB:CC:DD:EE:02");
  follow_and_identity_step();
  assert(!status().synced && !strcmp(status().name, "Manual"));
  name_follow_peer_update(true, "AA:BB:CC:DD:EE:02", "Bedroom");
  follow_and_identity_step();
  assert(!strcmp(stored_name, "Bedroom"));
  name_follow_peer_update(true, "AA:BB:CC:DD:EE:03", NULL);
  follow_and_identity_step();
  assert(!status().speaker_name[0] && !strcmp(stored_name, "Bedroom"));
  char long_name[100];
  memset(long_name, 'A', 62);
  memcpy(long_name + 62, "\xe4\xb8\xadZ", 5);
  name_follow_peer_update(true, "AA:BB:CC:DD:EE:03", long_name);
  follow_and_identity_step();
  assert(strlen(stored_name) == 62);
  name_follow_peer_update(true, "AA:BB:CC:DD:EE:04", "\xc0\x80");
  follow_and_identity_step();
  assert(!status().speaker_name[0]);
  name_follow_peer_update(true, "AA:BB:CC:DD:EE:04", "Speaker");
  storage_error = 2;
  follow_and_identity_step();
  assert(status().sync_error && strcmp(stored_name, "Speaker"));
  storage_error = 0;
  clock_ms += 5000;
  follow_and_identity_step();
  assert(!status().sync_error && !strcmp(stored_name, "Speaker"));
  storage_error = 2;
  assert(name_follow_set_enabled(false) != ESP_OK);
  assert(status().enabled);
  storage_error = 0;
  assert(name_follow_set_enabled(false) == ESP_OK);
  announce_error = 1;
  assert(name_follow_set_manual_name("Later") == ESP_OK);
  follow_and_identity_step();
  assert(!status().advertised);
  announce_error = 0;
  clock_ms += 5000;
  follow_and_identity_step();
  assert(status().advertised && !strcmp(advertised_name, "Later"));
  /* Reboot restores persisted policy/name without requiring the speaker yet. */
  loaded = false;
  assert(!status().enabled && !strcmp(status().name, "Later"));
  reset();
  timeouts = 2;
  request_body("{\"enabled\":true}", 16, 200);
  assert(commits == 1 && consumed == available);
  const char *invalid[] = {"{}",
                           "[]",
                           "null",
                           "{\"enabled\":1}",
                           "{\"enabled\":true,\"enabled\":false}",
                           "{\"enabled\":true} trailing",
                           "{\"enabled\\u0000x\":true}"};
  for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
    unsigned count = commits;
    request_body(invalid[i], strlen(invalid[i]), 400);
    assert(commits == count);
  }
  unsigned count = commits;
  request_body("{\"enabled\":false}", 19, 400);
  assert(commits == count);
  storage_error = 3;
  request_body("{\"enabled\":false}", 17, 500);
  assert(!status().enabled);
  /* NVS set can be durable before commit reports failure. Reload the real
   * values, including after reboot, without writing a second key. */
  reset();
  name_follow_peer_update(true, "AA:BB:CC:DD:EE:01", "Bedroom");
  storage_error = 3;
  assert(name_follow_set_enabled(true) == ESP_FAIL);
  assert(stored_follow && !stored_name[0] && !status().synced &&
         status().enabled);
  storage_error = 0;
  memset(&state, 0, sizeof(state));
  loaded = false;
  assert(status().enabled && !strcmp(status().name, "ANYPLAY Cube"));
  name_follow_peer_update(true, "AA:BB:CC:DD:EE:01", "Bedroom");
  storage_error = 3;
  follow_and_identity_step();
  assert(!strcmp(stored_name, "Bedroom"));
  assert(status().sync_error && !strcmp(status().name, "Bedroom") &&
         !status().advertised);
  storage_error = 0;
  clock_ms += 5000;
  follow_and_identity_step();
  assert(status().advertised && !status().sync_error);
  storage_error = 3;
  assert(name_follow_set_enabled(false) == ESP_FAIL);
  assert(!status().enabled);
  memset(&state, 0, sizeof(state));
  loaded = false;
  storage_error = 0;
  assert(!status().enabled && !strcmp(status().name, "Bedroom"));
  storage_error = 3;
  assert(name_follow_set_manual_name("Office") == ESP_FAIL);
  storage_error = 0;
  assert(!strcmp(status().name, "Office") && !status().advertised);
  follow_and_identity_step();
  assert(!strcmp(advertised_name, "Office"));
  puts("Name follow checks passed: opt-in, connected peer identity, UTF-8, "
       "write failures, persistence, live names and fragmented API.");
  return 0;
}
