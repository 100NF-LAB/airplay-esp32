/* Actual production services and HTTP handlers, with clock/NVS/network ports.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "esp_err.h"
static time_t fake_epoch = 1792886400;
static uint64_t fake_ms;
static char active_tz[128];
static time_t test_time(time_t *out) {
  if (out)
    *out = fake_epoch;
  return fake_epoch;
}
static int test_setenv(const char *key, const char *value, int replace) {
  assert(!strcmp(key, "TZ") && replace);
  snprintf(active_tz, sizeof(active_tz), "%s", value);
  return 0;
}
static void test_tzset(void) {
}
static struct tm *test_localtime_r(const time_t *value, struct tm *out) {
  /* UTC schedule fixtures; transition selection is separately checked below. */
  *out = *gmtime(value);
  return out;
}
#define time                      test_time
#define setenv                    test_setenv
#define tzset                     test_tzset
#define localtime_r               test_localtime_r
#define __atomic_load_n(p, o)     (*(p))
#define __atomic_store_n(p, v, o) (*(p) = (v))
#define __ATOMIC_ACQUIRE          0
#define __ATOMIC_RELEASE          0
#include "../main/services/device_time.c"
#include "../main/services/night_mode.c"
#include "../main/services/time_night_api.c"

static struct {
  unsigned char bytes[80];
  size_t size;
  bool exists;
} slots[2];
static unsigned writes, starts, sync_interval, led_cap = 100;
static int storage_failure;
static void (*sync_callback)(struct timeval *);
static int slot(const char *key) {
  return !strcmp(key, "civil_time")   ? 0
         : !strcmp(key, "night_mode") ? 1
                                      : (assert(0), 0);
}
esp_err_t nvs_open(const char *name, nvs_open_mode_t mode, nvs_handle_t *h) {
  assert(!strcmp(name, "airplay"));
  (void)mode;
  *h = 1;
  return storage_failure == 1 ? ESP_FAIL : ESP_OK;
}
void nvs_close(nvs_handle_t h) {
  (void)h;
}
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out,
                       size_t *size) {
  (void)h;
  int i = slot(key);
  if (!slots[i].exists)
    return ESP_ERR_NVS_NOT_FOUND;
  if (*size < slots[i].size)
    return ESP_ERR_NVS_INVALID_LENGTH;
  memcpy(out, slots[i].bytes, slots[i].size);
  *size = slots[i].size;
  if (storage_failure == 4)
    ((unsigned char *)out)[0] ^= 0x80;
  return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *data,
                       size_t size) {
  (void)h;
  ++writes;
  if (storage_failure == 2)
    return ESP_FAIL;
  int i = slot(key);
  memcpy(slots[i].bytes, data, size);
  slots[i].size = size;
  slots[i].exists = true;
  return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h) {
  (void)h;
  return storage_failure == 3 ? ESP_FAIL : ESP_OK;
}
int64_t esp_timer_get_time(void) {
  return fake_ms * 1000;
}
void vTaskDelay(TickType_t t) {
  (void)t;
}
void led_set_runtime_limit_percent(uint8_t cap) {
  led_cap = cap;
}
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *config) {
  assert(config->num_of_servers == 3 && !config->wait_for_sync);
  sync_callback = config->sync_cb;
  ++starts;
  return ESP_OK;
}
esp_err_t esp_netif_sntp_start(void) {
  ++starts;
  return ESP_OK;
}
void esp_sntp_set_sync_interval(uint32_t ms) {
  sync_interval = ms;
}
static const char *request_body;
static size_t request_available, consumed, receive_chunk = 3;
static char response[30000], response_status[64];
int httpd_req_recv(httpd_req_t *req, char *buffer, size_t size) {
  (void)req;
  if (size > receive_chunk)
    size = receive_chunk;
  if (size > request_available - consumed)
    size = request_available - consumed;
  memcpy(buffer, request_body + consumed, size);
  consumed += size;
  return size;
}
esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *s) {
  (void)req;
  strcpy(response_status, s);
  return ESP_OK;
}
esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *s) {
  (void)req;
  assert(!strcmp(s, "application/json"));
  return ESP_OK;
}
esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *k, const char *v) {
  (void)req;
  assert(!strcmp(k, "Cache-Control") && !strcmp(v, "no-store"));
  return ESP_OK;
}
esp_err_t httpd_resp_send(httpd_req_t *req, const char *s, ssize_t n) {
  (void)req;
  assert(n == HTTPD_RESP_USE_STRLEN);
  snprintf(response, sizeof(response), "%s", s);
  return ESP_OK;
}
esp_err_t httpd_resp_send_500(httpd_req_t *req) {
  return httpd_resp_set_status(req, "500 Internal Server Error");
}
static cJSON *call(esp_err_t (*handler)(httpd_req_t *), const char *body,
                   size_t declared, int code) {
  request_body = body;
  request_available = strlen(body);
  consumed = 0;
  response[0] = 0;
  response_status[0] = 0;
  httpd_req_t req = {.content_len = declared};
  handler(&req);
  assert(atoi(response_status) == code);
  cJSON *json = cJSON_Parse(response);
  assert(json);
  return json;
}
static void set_minute(unsigned minute) {
  fake_epoch = 1792886400 + (time_t)minute * 60;
}
int main(void) {
  assert(device_time_init() == ESP_OK && night_mode_init() == ESP_OK);
  assert(device_time_zone_count() == 598 && device_time_zone_name(598) == NULL);
  assert(!strcmp(device_time_zone_rule("Asia/Shanghai"), "CST-8"));
  assert(device_time_zone_rule("America/New_York") &&
         device_time_zone_rule("US/Eastern"));
  assert(!device_time_zone_rule("Mars/Olympus") &&
         device_time_set_timezone("Mars/Olympus", false) ==
             ESP_ERR_INVALID_ARG);
  device_time_status_t t;
  assert(device_time_get_status(&t) == ESP_OK && !t.trusted && !t.timezone[0]);
  assert(device_time_set_timezone("Asia/Shanghai", true) == ESP_OK);
  unsigned count = writes;
  assert(device_time_set_timezone("Europe/London", true) == ESP_OK &&
         writes == count);
  assert(device_time_get_status(&t) == ESP_OK &&
         !strcmp(t.timezone, "Asia/Shanghai") &&
         !strcmp(t.timezone_source, "browser"));
  assert(device_time_set_timezone("UTC", false) == ESP_OK);
  assert(device_time_request_sync() == ESP_ERR_INVALID_STATE);
  process_time();
  assert(starts == 0);
  device_time_network_changed(true);
  process_time();
  assert(starts == 1 && sync_interval == 3600000);
  fake_ms = 31000;
  process_time();
  assert(device_time_get_status(&t) == ESP_OK &&
         !strcmp(t.last_error, "sync_timeout"));
  struct timeval tv = {.tv_sec = fake_epoch};
  sync_callback(&tv);
  process_time();
  assert(device_time_get_status(&t) == ESP_OK && t.trusted && !t.last_error);
  fake_ms += 3600001;
  process_time();
  assert(starts == 2);
  assert(device_time_get_status(&t) == ESP_OK && t.syncing);
  fake_ms += 30001;
  process_time();
  assert(device_time_get_status(&t) == ESP_OK && t.last_error);
  sync_callback(&tv);
  process_time();
  assert(device_time_get_status(&t) == ESP_OK && !t.last_error);
  device_time_network_changed(false);
  process_time();
  assert(device_time_get_status(&t) == ESP_OK && t.trusted &&
         !t.network_connected);
  device_time_network_changed(true);
  process_time();
  assert(starts == 3);
  assert(night_mode_in_window(23 * 60, 22 * 60, 7 * 60) &&
         night_mode_in_window(0, 22 * 60, 7 * 60));
  assert(!night_mode_in_window(7 * 60, 22 * 60, 7 * 60) &&
         !night_mode_in_window(60, 60, 60));
  trusted = false;
  night_mode_config_t cfg = {true, 22 * 60, 7 * 60, 60, 20};
  assert(night_mode_set_config(&cfg) == ESP_OK);
  set_minute(23 * 60);
  night_mode_refresh();
  assert(night_mode_volume_limit_percent() == 100);
  night_mode_status_t n;
  assert(night_mode_get_status(&n) == ESP_OK && n.waiting_for_time &&
         !n.active);
  trusted = true;
  night_mode_refresh();
  assert(night_mode_volume_limit_percent() == 60 && led_cap == 20);
  assert(night_mode_limit_q15(32768) == 11796 &&
         night_mode_limit_steps(127, 127) == 76 &&
         night_mode_limit_steps(32, 32) == 19);
  set_minute(7 * 60);
  night_mode_refresh();
  assert(night_mode_volume_limit_percent() == 60 && led_cap == 100);
  night_mode_user_volume_changed();
  assert(night_mode_volume_limit_percent() == 100);
  set_minute(23 * 60);
  cfg.volume_limit = 0;
  cfg.led_limit = 0;
  assert(night_mode_set_config(&cfg) == ESP_OK);
  assert(night_mode_limit_steps(127, 127) == 0 &&
         night_mode_limit_q15(32768) == 0 && led_cap == 0);
  storage_failure = 2;
  cfg.volume_limit = 50;
  assert(night_mode_set_config(&cfg) == ESP_FAIL);
  assert(night_mode_volume_limit_percent() == 0);
  storage_failure = 3;
  assert(night_mode_set_config(&cfg) == ESP_FAIL);
  storage_failure = 0;
  assert(night_mode_get_status(&n) == ESP_OK && n.config.volume_limit == 50);
  storage_failure = 3;
  assert(device_time_set_timezone("Europe/London", false) == ESP_FAIL);
  storage_failure = 0;
  assert(device_time_get_status(&t) == ESP_OK &&
         !strcmp(t.timezone, "Europe/London"));
  storage_failure = 4;
  assert(device_time_set_timezone("UTC", false) != ESP_OK);
  storage_failure = 0;
  assert(device_time_get_status(&t) == ESP_OK && !strcmp(t.timezone, "UTC"));
  const char *bad[] = {
      "{}", "[]", "{\"timezone\":\"UTC\",\"timezone\":\"UTC\"}",
      "{\"timezone\":\"UTC\\u0000x\"}", "{\"timezone\":\"UTC\"} junk"};
  for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
    count = writes;
    cJSON_Delete(call(time_api_post_handler, bad[i], strlen(bad[i]), 400));
    assert(writes == count);
  }
  cJSON_Delete(call(time_api_post_handler, "{\"timezone\":\"UTC\"}", 22, 400));
  const char *good = "{\"enabled\":true,\"start\":\"22:00\",\"end\":\"07:00\","
                     "\"volume_limit\":60,\"led_limit\":20}";
  cJSON *json = call(night_api_post_handler, good, strlen(good), 200);
  assert(consumed == strlen(good));
  assert(cJSON_IsTrue(cJSON_GetObjectItem(json, "success")));
  cJSON_Delete(json);
  const char *bad_night = "{\"enabled\":true,\"start\":\"24:00\",\"end\":\"07:"
                          "00\",\"volume_limit\":60,\"led_limit\":20}";
  cJSON_Delete(call(night_api_post_handler, bad_night, strlen(bad_night), 400));
  device_time_network_changed(false);
  cJSON_Delete(call(time_api_sync_handler, "{}", 2, 503));
  device_time_network_changed(true);
  cJSON_Delete(call(time_api_sync_handler, "{}", 2, 202));
  json = call(time_api_zones_handler, "", 0, 200);
  assert(cJSON_GetArraySize(cJSON_GetObjectItem(json, "zones")) == 598);
  cJSON_Delete(json);
  /* Morocco's Ramadan follows explicit TZif transitions, not its permanent
   * +1 footer. Verify the actual rule selector uses the bounded offset. */
  assert(device_time_set_timezone("Africa/Casablanca", false) == ESP_OK);
  apply_timezone_now(1771372800);
  assert(!strcmp(active_tz, "UTC+0:00:00"));
  apply_timezone_now(1782864000);
  assert(!strcmp(active_tz, "UTC-1:00:00"));
  puts("Time/night services passed: NTP lifecycle, full zones, irregular DST, "
       "persistence failures, schedules, no-rise hold, zero caps and "
       "fragmented APIs");
  return 0;
}
