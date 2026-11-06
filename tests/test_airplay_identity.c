#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define __atomic_load_n(pointer, order)           (*(pointer))
#define __atomic_store_n(pointer, value, order)   (*(pointer) = (value))
#define __atomic_add_fetch(pointer, value, order) (*(pointer) += (value))
static unsigned test_exchange(void *at, unsigned value, size_t bytes) {
  unsigned old = bytes == 1 ? *(uint8_t *)at : *(unsigned *)at;
  if (bytes == 1)
    *(uint8_t *)at = (uint8_t)value;
  else
    *(unsigned *)at = value;
  return old;
}
#define __atomic_exchange_n(pointer, value, order) \
  test_exchange(pointer, value, sizeof(*(pointer)))
#include "../main/services/airplay_identity.c"
#include "../main/services/airplay_identity_api.c"

static uint8_t stored[5];
static bool stored_exists;
static unsigned commits, writes, announcements;
static int storage_error, announcement_error;
static uint64_t clock_ms;
static char saved_name[65] = "Living Room";
static char sent_base[65], sent_name[51], sent_model[32];
static const char *request;
static size_t consumed, available;
static unsigned read_timeouts;
static char response[1024], response_status[64];

int64_t esp_timer_get_time(void) {
  return (int64_t)clock_ms * 1000;
}
void vTaskDelay(TickType_t ticks) {
  clock_ms += ticks;
}
const char *esp_err_to_name(esp_err_t err) {
  (void)err;
  return "TEST_ERROR";
}
esp_err_t nvs_open(const char *space, nvs_open_mode_t mode, nvs_handle_t *h) {
  assert(!strcmp(space, "airplay"));
  (void)mode;
  *h = 1;
  return storage_error == 1 ? ESP_FAIL : ESP_OK;
}
void nvs_close(nvs_handle_t h) {
  (void)h;
}
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *data,
                       size_t *size) {
  (void)h;
  assert(!strcmp(key, "ap_identity"));
  if (storage_error == 4)
    return ESP_FAIL;
  if (!stored_exists)
    return ESP_ERR_NVS_NOT_FOUND;
  assert(*size >= sizeof(stored));
  memcpy(data, stored, sizeof(stored));
  *size = sizeof(stored);
  return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *data,
                       size_t size) {
  (void)h;
  assert(!strcmp(key, "ap_identity") && size == sizeof(stored));
  ++writes;
  if (storage_error == 2)
    return ESP_FAIL;
  memcpy(stored, data, size);
  stored_exists = true;
  return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h) {
  (void)h;
  ++commits;
  return storage_error == 3 ? ESP_FAIL : ESP_OK;
}
esp_err_t settings_get_device_name(char *out, size_t size) {
  assert(size > strlen(saved_name));
  strcpy(out, saved_name);
  return ESP_OK;
}
esp_err_t mdns_airplay_update_identity(const char *base, const char *name,
                                       const char *model) {
  ++announcements;
  if (announcement_error)
    return ESP_FAIL;
  strcpy(sent_base, base);
  strcpy(sent_name, name);
  strcpy(sent_model, model);
  return ESP_OK;
}
int httpd_req_recv(httpd_req_t *req, char *out, size_t length) {
  (void)req;
  if (read_timeouts) {
    --read_timeouts;
    return HTTPD_SOCK_ERR_TIMEOUT;
  }
  if (length > 1)
    length = 1;
  if (length > available - consumed)
    length = available - consumed;
  memcpy(out, request + consumed, length);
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
  uint8_t defaults[] = {1, 1, 1, 1, 0};
  memcpy(config, defaults, sizeof(config));
  model_index = 1;
  config_loaded = advertised = stored_exists = false;
  bt_mailbox = 0;
  input_generation = 1;
  observed_generation = 0;
  retry_at = 0;
  clock_ms = 1000;
  commits = writes = announcements = 0;
  storage_error = announcement_error = 0;
  base_name[0] = display_name[0] = announced_base[0] = announced_name[0] = 0;
  announced_model = NULL;
  strcpy(saved_name, "Living Room");
}
static airplay_identity_status_t status(void) {
  airplay_identity_status_t value;
  assert(airplay_identity_get_status(&value) == ESP_OK);
  return value;
}
static void post(const char *body, size_t declared, unsigned code) {
  request = body;
  available = strlen(body);
  consumed = 0;
  response[0] = 0;
  response_status[0] = 0;
  httpd_req_t req = {.content_len = declared};
  airplay_identity_api_post_handler(&req);
  assert((unsigned)atoi(response_status) == code);
}
int main(void) {
  assert(airplay_identity_init() == ESP_OK);
  reset();
  assert(!strcmp(status().icon, "homepod_mini"));
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  assert(!strcmp(status().name, "\xe2\x9a\xa0\xef\xb8\x8f Living Room"));
  assert(status().disconnected_warning && status().battery_warning &&
         !status().battery_critical_only);
#else
  assert(!strcmp(status().name, "Living Room"));
#endif
  assert(!status().advertised);
  process_identity();
  assert(status().advertised && announcements == 1 && !writes);
  process_identity();
  assert(announcements == 1);
  for (size_t i = 0; i < sizeof(icons) / sizeof(icons[0]); ++i) {
    assert(airplay_identity_set(icons[i].icon, NULL, NULL, NULL) == ESP_OK);
    assert(!strcmp(airplay_identity_get_model(), icons[i].model));
    process_identity();
    assert(!strcmp(sent_model, icons[i].model) && status().advertised);
  }
  assert(airplay_identity_set("invalid", NULL, NULL, NULL) ==
         ESP_ERR_INVALID_ARG);
  assert(airplay_identity_set(NULL, NULL, NULL, NULL) == ESP_ERR_INVALID_ARG);
  unsigned before = writes;
  assert(airplay_identity_set("speaker", NULL, NULL, NULL) == ESP_OK);
  assert(writes == before);
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  airplay_identity_bt_update(true, NULL);
  process_identity();
  assert(!strcmp(sent_name, saved_name));
  airplay_identity_bt_update(true, "warning");
  process_identity();
  assert(!strcmp(sent_name, "\xf0\x9f\xaa\xab Living Room"));
  bool enabled = true, disabled = false;
  assert(airplay_identity_set(NULL, NULL, NULL, &enabled) == ESP_OK);
  process_identity();
  assert(!strcmp(sent_name, saved_name));
  airplay_identity_bt_update(true, "critical");
  process_identity();
  assert(!strcmp(sent_name, "\xf0\x9f\xaa\xab Living Room"));
  airplay_identity_bt_update(false, "critical");
  process_identity();
  assert(!strcmp(sent_name, "\xe2\x9a\xa0\xef\xb8\x8f Living Room"));
  assert(airplay_identity_set(NULL, &disabled, NULL, NULL) == ESP_OK);
  process_identity();
  assert(!strcmp(sent_name, saved_name));
  airplay_identity_bt_update(true, "unknown");
  process_identity();
  assert(!strcmp(sent_name, saved_name));
  assert(airplay_identity_set(NULL, NULL, &disabled, NULL) == ESP_OK);
  airplay_identity_bt_update(true, "critical");
  process_identity();
  assert(!strcmp(sent_name, saved_name));
  read_timeouts = 2;
  post("{\"disconnected_warning\":true,\"battery_warning\":true,\"battery_"
       "warning_level\":\"warning\"}",
       strlen("{\"disconnected_warning\":true,\"battery_warning\":true,"
              "\"battery_warning_level\":\"warning\"}"),
       200);
#else
  post("{\"battery_warning\":true}", 24, 400);
#endif
  /* A 4-byte code point must not be split by RAOP's 50-byte name budget. */
  airplay_identity_bt_update(true, NULL);
  memset(saved_name, 'A', 48);
  strcpy(saved_name + 48, "\xf0\x9f\x94\x8a");
  airplay_identity_name_changed();
  process_identity();
  assert(strlen(sent_name) == 48 && strlen(sent_base) == 52);
  assert(writes == commits);
  unsigned count = announcements;
  strcpy(saved_name, "New Room");
  airplay_identity_name_changed();
  announcement_error = 1;
  process_identity();
  assert(!status().advertised && announcements == count + 1);
  announcement_error = 0;
  clock_ms += 4999;
  process_identity();
  assert(!status().advertised && announcements == count + 1);
  ++clock_ms;
  process_identity();
  assert(status().advertised && !strcmp(sent_base, "New Room"));
  const char *invalid[] = {"{}",
                           "[]",
                           "[1]",
                           "null",
                           "{\"icon\":1}",
                           "{\"icon\":\"invalid\"}",
                           "{\"icon\":\"homepod\",\"icon\":\"speaker\"}",
                           "{\"battery_warning_level\":\"low\"}",
                           "{\"icon\":\"homepod\",\"unknown\":true}",
                           "{\"icon\\u0000x\":\"homepod\"}",
                           "{\"icon\":\"homepod\"} trailing"};
  for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
    before = writes;
    post(invalid[i], strlen(invalid[i]), 400);
    assert(writes == before);
  }
  post("{\"icon\":\"homepod\"}", 19, 400); /* Truncated body. */
  storage_error = 2;
  assert(airplay_identity_set("homepod", NULL, NULL, NULL) == ESP_FAIL);
  storage_error = 0;
  assert(!strcmp(status().icon, "speaker"));
  storage_error = 3;
  assert(airplay_identity_set("homepod", NULL, NULL, NULL) == ESP_FAIL);
  /* A failed commit can still be durable. Reload the real stored blob. */
  storage_error = 0;
  assert(!strcmp(status().icon, "homepod"));
  config_loaded = false;
  storage_error = 4;
  airplay_identity_status_t value;
  assert(airplay_identity_get_status(&value) == ESP_FAIL);
  storage_error = 0;
  stored[1] = 99;
  assert(airplay_identity_get_status(&value) == ESP_ERR_INVALID_STATE);
  puts("AirPlay identity: presets, warnings, UTF-8 bounds, durable errors, "
       "retry and strict API passed");
  return 0;
}
