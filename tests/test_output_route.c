/* Actual route persistence/API code with deterministic hardware and transport.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define __atomic_load_n(pointer, order)         (*(pointer))
#define __atomic_store_n(pointer, value, order) (*(pointer) = (value))
#include "../main/audio/output_route.c"
#include "../main/audio/output_route_api.c"

static uint64_t clock_ms;
static uint8_t saved[16];
static size_t saved_length;
static bool storage_present, durable_on_set, usb_ready, usb_stopped = true;
static bool usb_wanted, bt_enabled = true, bt_quiet = true, status_fail;
static esp_err_t set_error, commit_error;
static unsigned writes;
static const char *request;
static size_t received, available, fragment = 2;
static unsigned timeouts;
static char response[1024], response_status[64];

int64_t esp_timer_get_time(void) {
  return clock_ms * 1000;
}
void vTaskDelay(TickType_t ticks) {
  clock_ms += ticks;
}
esp_err_t nvs_open(const char *space, int mode, nvs_handle_t *handle) {
  (void)mode;
  assert(!strcmp(space, "airplay"));
  *handle = 1;
  return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *value,
                       size_t *length) {
  (void)h;
  assert(!strcmp(key, "usb_route"));
  if (!storage_present)
    return ESP_ERR_NVS_NOT_FOUND;
  if (*length < saved_length)
    return ESP_ERR_NVS_INVALID_LENGTH;
  memcpy(value, saved, saved_length);
  *length = saved_length;
  return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *value,
                       size_t length) {
  (void)h;
  assert(!strcmp(key, "usb_route"));
  ++writes;
  if (!set_error || durable_on_set) {
    memcpy(saved, value, length);
    saved_length = length;
    storage_present = true;
  }
  return set_error;
}
esp_err_t nvs_commit(nvs_handle_t h) {
  (void)h;
  return commit_error;
}
void nvs_close(nvs_handle_t h) {
  (void)h;
}
void usb_host_output_retry(void) {
}
esp_err_t usb_host_output_init(void) {
  return ESP_OK;
}
void usb_host_output_set_active(bool active) {
  usb_wanted = active;
}
bool usb_host_output_available(void) {
  return usb_ready;
}
bool usb_host_output_stopped(void) {
  return usb_stopped;
}
uint32_t usb_host_output_sample_rate(void) {
  return 48000;
}
cJSON *usb_host_output_get_status(void) {
  return status_fail ? NULL : cJSON_CreateObject();
}
void bt_uart_set_output_enabled(bool enabled) {
  bt_enabled = enabled;
}
bool bt_uart_output_quiet(void) {
  return bt_quiet;
}
int httpd_req_recv(httpd_req_t *req, char *buffer, size_t length) {
  (void)req;
  if (timeouts) {
    --timeouts;
    return HTTPD_SOCK_ERR_TIMEOUT;
  }
  if (length > fragment)
    length = fragment;
  if (length > available - received)
    length = available - received;
  memcpy(buffer, request + received, length);
  received += length;
  return length;
}
esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *status) {
  (void)req;
  snprintf(response_status, sizeof(response_status), "%s", status);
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
  (void)length;
  snprintf(response, sizeof(response), "%s", body);
  return ESP_OK;
}
esp_err_t httpd_resp_send_500(httpd_req_t *req) {
  return httpd_resp_set_status(req, "500 Internal Server Error");
}
static void post(const char *body, size_t declared, int expected) {
  request = body;
  available = strlen(body);
  received = 0;
  response[0] = 0;
  strcpy(response_status, "200 OK");
  httpd_req_t req = {.content_len = declared};
  output_route_api_post_handler(&req);
  assert(atoi(response_status) == expected);
}
int main(void) {
  assert(output_route_init() == ESP_OK && automatic);
  assert(output_route_set_auto(false) == ESP_OK && !automatic);
  assert(saved_length == 4 && saved[0] == 1 && saved[1] == 0 && !saved[2] &&
         !saved[3]);
  automatic = true;
  assert(load_policy() == ESP_OK && !automatic); /* reboot */
  set_error = ESP_FAIL;
  assert(output_route_set_auto(true) == ESP_FAIL && !automatic);
  set_error = ESP_OK;
  commit_error = ESP_FAIL;
  assert(output_route_set_auto(true) == ESP_FAIL &&
         automatic); /* durable set, failed commit */
  commit_error = ESP_OK;
  saved[0] = 9;
  assert(load_policy() == ESP_ERR_INVALID_STATE);
  saved[0] = 1;
  saved[2] = 1;
  assert(load_policy() == ESP_ERR_INVALID_STATE);
  saved[2] = 0;
  saved_length = 3;
  assert(load_policy() == ESP_ERR_INVALID_STATE);
  saved_length = 4;
  const char *off = "{\"auto_usb\":false}";
  timeouts = 2;
  post(off, strlen(off), 200);
  assert(!automatic);
  unsigned before = writes;
  post(off, strlen(off) + 3, 400);
  assert(writes == before);
  post("{\"auto_usb\":1}", 14, 400);
  assert(writes == before);
  const char *duplicate = "{\"auto_usb\":true,\"auto_usb\":false}";
  post(duplicate, strlen(duplicate), 400);
  assert(writes == before);
  set_error = ESP_FAIL;
  post("{\"auto_usb\":true}", 17, 500);
  assert(!automatic);
  set_error = ESP_OK;
  status_fail = true;
  httpd_req_t req = {0};
  strcpy(response_status, "200 OK");
  output_route_api_get_handler(&req);
  assert(atoi(response_status) == 500);
  status_fail = false;

  automatic = true;
  policy = (output_route_policy_t){0};
  output_route_set_playback_active(false);
  update_locked();
  assert(usb_wanted && bt_enabled); /* idle enumeration starts */
  usb_ready = true;
  usb_stopped = false;
  update_locked();
  assert(policy.phase == ROUTE_STOP_OLD && !bt_enabled);
  clock_ms = 121;
  update_locked();
  assert(output_route_is_usb() && output_route_sample_rate() == 48000);
  output_route_set_playback_active(true);
  output_route_report_gain(32768);
  automatic = false;
  clock_ms = 130;
  output_route_update();
  assert(output_route_is_usb() && usb_wanted && !bt_enabled);
  output_route_report_gain(0);
  clock_ms = 140;
  output_route_update();
  assert(!usb_wanted && !bt_enabled && output_route_is_usb());
  clock_ms = 5000;
  output_route_update();
  assert(!bt_enabled); /* not stopped yet */
  usb_ready = false;
  usb_stopped = true;
  clock_ms = 5010;
  output_route_update();
  clock_ms = 5129;
  output_route_update();
  assert(!bt_enabled);
  clock_ms = 5130;
  assert(output_route_update());
  assert(bt_enabled && !output_route_is_usb());
  puts("Output route passed: NVS version/readback, fragmented API, failures, "
       "idle selection, fade/stop/drain");
  return 0;
}
