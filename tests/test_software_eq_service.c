/* Exercises production service + HTTP parser with deterministic RTOS/NVS I/O.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "software_eq_host/math_compat.h"
#ifdef __TINYC__
#define __atomic_load_n(p, order)     (*(p))
#define __atomic_store_n(p, v, order) (*(p) = (v))
static uint32_t host_exchange(uint32_t *p, uint32_t value) {
  uint32_t old = *p;
  *p = value;
  return old;
}
#define __atomic_exchange_n(p, v, order) host_exchange(p, v)
#endif
#include "../main/audio/software_eq_dsp.c"
#include "../main/audio/software_eq.c"
#include "../main/audio/software_eq_api.c"

static int64_t clock_us = 1000000;
static uint32_t rng = 42;
static unsigned char flash[sizeof(eq_storage_t)];
static bool flash_exists;
static bool stale_write;
static esp_err_t read_failure, set_failure, commit_failure;
static unsigned writes, commits, takes;
static const char *incoming;
static size_t incoming_size, incoming_offset, fragment = 7;
static unsigned recv_timeouts;
static char response_body[30000], response_status[64];

int64_t esp_timer_get_time(void) {
  return clock_us++;
}
uint32_t esp_random(void) {
  return ++rng;
}
SemaphoreHandle_t xSemaphoreCreateMutex(void) {
  return (void *)1;
}
BaseType_t xSemaphoreTake(SemaphoreHandle_t handle, TickType_t wait) {
  (void)wait;
  ++takes;
  return handle != NULL;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t handle) {
  return handle != NULL;
}
void vSemaphoreDelete(SemaphoreHandle_t handle) {
  (void)handle;
}
BaseType_t xTaskCreate(void (*task)(void *), const char *name, uint32_t stack,
                       void *parameter, unsigned priority, void *handle) {
  (void)task;
  (void)name;
  (void)stack;
  (void)parameter;
  (void)priority;
  (void)handle;
  return pdPASS;
}
void vTaskDelay(TickType_t ticks) {
  clock_us += ticks * 1000;
}
esp_err_t nvs_open(const char *space, int mode, nvs_handle_t *handle) {
  assert(!strcmp(space, "airplay"));
  (void)mode;
  *handle = 1;
  return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key, void *value,
                       size_t *length) {
  (void)handle;
  assert(!strcmp(key, "software_eq"));
  if (read_failure)
    return read_failure;
  if (!flash_exists)
    return ESP_ERR_NVS_NOT_FOUND;
  assert(*length >= sizeof(flash));
  memcpy(value, flash, sizeof(flash));
  *length = sizeof(flash);
  return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *value,
                       size_t length) {
  (void)handle;
  assert(!strcmp(key, "software_eq") && length == sizeof(flash));
  ++writes;
  if (set_failure)
    return set_failure;
  if (stale_write)
    return ESP_OK;
  memcpy(flash, value, length);
  flash_exists = true;
  return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t handle) {
  (void)handle;
  ++commits;
  return commit_failure;
}
void nvs_close(nvs_handle_t handle) {
  (void)handle;
}
int httpd_req_recv(httpd_req_t *req, char *buffer, size_t length) {
  (void)req;
  if (recv_timeouts) {
    --recv_timeouts;
    return HTTPD_SOCK_ERR_TIMEOUT;
  }
  size_t count = incoming_size - incoming_offset;
  if (count > fragment)
    count = fragment;
  if (count > length)
    count = length;
  memcpy(buffer, incoming + incoming_offset, count);
  incoming_offset += count;
  return (int)count;
}
esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *status) {
  (void)req;
  strcpy(response_status, status);
  return ESP_OK;
}
esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *type) {
  (void)req;
  (void)type;
  return ESP_OK;
}
esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *name,
                             const char *value) {
  (void)req;
  (void)name;
  (void)value;
  return ESP_OK;
}
esp_err_t httpd_resp_send(httpd_req_t *req, const char *body, ssize_t length) {
  (void)req;
  size_t count =
      length == HTTPD_RESP_USE_STRLEN ? strlen(body) : (size_t)length;
  assert(count < sizeof(response_body));
  memcpy(response_body, body, count);
  response_body[count] = 0;
  return ESP_OK;
}
esp_err_t httpd_resp_send_500(httpd_req_t *req) {
  (void)req;
  strcpy(response_status, "500 Internal Server Error");
  return ESP_OK;
}

static cJSON *post_raw(const char *body, size_t actual, size_t declared,
                       int expected) {
  incoming = body;
  incoming_size = actual;
  incoming_offset = 0;
  response_body[0] = response_status[0] = 0;
  httpd_req_t req = {declared};
  software_eq_api_post_handler(&req);
  assert(atoi(response_status) == expected);
  cJSON *reply_body = cJSON_Parse(response_body);
  assert(reply_body);
  assert(cJSON_IsTrue(field(reply_body, "success")) == (expected == 200));
  return reply_body;
}

static cJSON *post_json(cJSON *value, int expected) {
  char *json = cJSON_PrintUnformatted(value);
  cJSON_Delete(value);
  cJSON *answer = post_raw(json, strlen(json), strlen(json), expected);
  free(json);
  return answer;
}

static cJSON *mutation(const char *action, const char *token, unsigned sequence,
                       const software_eq_config_t *config) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "action", action);
  cJSON_AddStringToObject(json, "token", token);
  cJSON_AddNumberToObject(json, "sequence", sequence);
  cJSON_AddItemToObject(json, "config", config_json(config));
  return json;
}

int main(void) {
  assert(software_eq_init() == ESP_OK);
  software_eq_status_t s;
  assert(software_eq_get_status(&s) == ESP_OK && !s.preview && s.design.flat);
  char token[17], another[17];
  const char *client = "browser-client-0001";
  assert(software_eq_acquire(client, 1, token) == SOFTWARE_EQ_CONFLICT);
  assert(software_eq_acquire(client, 0, token) == ESP_OK);
  assert(software_eq_acquire("browser-client-0002", 0, another) ==
         SOFTWARE_EQ_CONFLICT);
  software_eq_config_t custom = s.saved;
  custom.preset = 0;
  custom.bands[0].gain_db = 6;
  assert(software_eq_preview(token, 1, &custom) == ESP_OK);
  assert(software_eq_preview(token, 1, &custom) == SOFTWARE_EQ_CONFLICT);
  assert(writes == 0 && commits == 0);
  clock_us += 29000000;
  assert(software_eq_heartbeat(token) == ESP_OK);
  clock_us += 2000000;
  service_pending();
  assert(software_eq_get_status(&s) == ESP_OK && s.preview);
  clock_us += 30000000;
  service_pending();
  assert(software_eq_get_status(&s) == ESP_OK && !s.preview &&
         s.config.preset == 1);
  assert(software_eq_preview(token, 2, &custom) == SOFTWARE_EQ_CONFLICT);
  assert(software_eq_acquire(client, 0, token) == ESP_OK);
  assert(software_eq_preview(token, 1, &custom) == ESP_OK);
  assert(software_eq_cancel(token) == ESP_OK);
  assert(software_eq_get_status(&s) == ESP_OK && s.design.flat);

  /* Persist custom; a later named preset must preserve the custom bank. */
  assert(software_eq_acquire(client, 0, token) == ESP_OK);
  assert(software_eq_save(token, 1, &custom) == ESP_OK && writes == 1);
  assert(software_eq_get_status(&s) == ESP_OK && s.revision == 1 &&
         s.saved.bands[0].gain_db == 6);
  software_eq_config_t bass;
  software_eq_preset(2, &bass);
  assert(software_eq_acquire(client, 1, token) == ESP_OK);
  assert(software_eq_save(token, 1, &bass) == ESP_OK);
  assert(software_eq_get_status(&s) == ESP_OK && s.custom[0].gain_db == 6);
  eq_storage_t reboot;
  assert(storage_read(&reboot) == ESP_OK && reboot.saved.preset == 2 &&
         reboot.custom[0].gain_db == 6);

  /* Failed writes roll back to actual NVS; a durable set + failed commit is
   * reported as failure but status must tell the truth about stored content. */
  assert(software_eq_acquire(client, 2, token) == ESP_OK);
  set_failure = ESP_FAIL;
  assert(software_eq_save(token, 1, &custom) == ESP_FAIL);
  set_failure = 0;
  assert(software_eq_get_status(&s) == ESP_OK && s.saved.preset == 2 &&
         s.revision == 2);
  assert(software_eq_acquire(client, 2, token) == ESP_OK);
  commit_failure = ESP_FAIL;
  assert(software_eq_save(token, 1, &custom) == ESP_FAIL);
  commit_failure = 0;
  assert(software_eq_get_status(&s) == ESP_OK && s.saved.preset == 0 &&
         s.revision == 3);
  assert(software_eq_acquire(client, 3, token) == ESP_OK);
  read_failure = ESP_FAIL;
  assert(software_eq_save(token, 1, &bass) == ESP_FAIL);
  assert(software_eq_get_status(&s) == ESP_OK && s.storage_error);
  assert(software_eq_acquire(client, 3, token) == ESP_ERR_INVALID_STATE);
  read_failure = 0;
  service_pending();
  assert(software_eq_get_status(&s) == ESP_OK && !s.storage_error &&
         s.revision == 4);

  /* Rate request cannot take the control mutex or generate coefficients on
   * the audio task. The worker publishes readiness before PCM is resumed. */
  unsigned old_takes = takes;
  uint32_t old_generation = generation;
  assert(software_eq_set_sample_rate(48000) == ESP_ERR_NOT_FINISHED);
  assert(!software_eq_sample_rate_ready(48000));
  assert(takes == old_takes && generation == old_generation);
  service_pending();
  assert(software_eq_sample_rate_ready(48000));
  assert(software_eq_set_sample_rate(48000) == ESP_OK);
  int16_t pcm[256] = {0};
  software_eq_process(pcm, 128);
  assert(engine.current.design.sample_rate == 48000);
  assert(software_eq_set_sample_rate(44100) == ESP_ERR_NOT_FINISHED);
  assert(software_eq_set_sample_rate(48000) == ESP_OK);
  service_pending();
  assert(software_eq_sample_rate_ready(48000));
  assert(software_eq_set_sample_rate(96000) == ESP_ERR_INVALID_ARG);

  /* Multiple previews inside one fade are coalesced: the audio owner keeps
   * its ongoing transition instead of jumping its interpolation backwards. */
  assert(software_eq_acquire(client, 4, token) == ESP_OK);
  custom.bands[0].gain_db = 3;
  assert(software_eq_preview(token, 1, &custom) == ESP_OK);
  software_eq_process(pcm, 64);
  uint32_t position = engine.fade_position;
  custom.bands[0].gain_db = 9;
  assert(software_eq_preview(token, 2, &custom) == ESP_OK);
  software_eq_process(pcm, 64);
  assert(engine.fade_position == position + 64);
  assert(applied_generation != generation);
  for (unsigned i = 0; i < 20; ++i)
    software_eq_process(pcm, 128);
  assert(applied_generation == generation && !engine.fade_frames);
  assert(software_eq_get_status(&s) == ESP_OK && s.steady_timing.blocks &&
         s.crossfade_timing.blocks);
  assert(software_eq_cancel(token) == ESP_OK);

  /* HTTP: full, deliberately fragmented bodies; timeouts, strict schema,
   * truncated JSON, NUL injection and half-dB gain validation. */
  const char *acquire = "{\"action\":\"acquire\",\"client_id\":\"browser-"
                        "client-0001\",\"base_revision\":4}";
  recv_timeouts = 2;
  cJSON *answer = post_raw(acquire, strlen(acquire), strlen(acquire), 200);
  strcpy(token, text_field(answer, "token"));
  cJSON_Delete(answer);
  cJSON_Delete(post_json(mutation("preview", token, 1, &custom), 200));
  answer = post_raw(acquire, strlen(acquire), strlen(acquire), 200);
  assert(!strcmp(text_field(answer, "token"), token));
  assert(field(field(answer, "preview"), "sequence")->valueint == 1);
  assert(!strcmp(text_field(field(answer, "preview"), "client_id"), client));
  cJSON_Delete(answer);
  cJSON_Delete(post_json(mutation("preview", token, 1, &custom), 409));
  custom.bands[0].gain_db = 3.1f;
  cJSON_Delete(post_json(mutation("preview", token, 2, &custom), 400));
  custom.bands[0].gain_db = 3;
  cJSON_Delete(post_raw(acquire, strlen(acquire) - 4, strlen(acquire), 400));
  recv_timeouts = 3;
  cJSON_Delete(post_raw(acquire, strlen(acquire), strlen(acquire), 400));
  const char *bad = "{\"action\":\"cancel\\u0000extra\",\"token\":\"x\"}";
  cJSON_Delete(post_raw(bad, strlen(bad), strlen(bad), 400));
  char injected[] = "{\"action\":\"cancel\"}\0ignored";
  cJSON_Delete(
      post_raw(injected, sizeof(injected) - 1, sizeof(injected) - 1, 400));
  set_failure = ESP_FAIL;
  cJSON_Delete(post_json(mutation("save", token, 2, &custom), 500));
  set_failure = 0;
  assert(software_eq_get_status(&s) == ESP_OK && !s.preview &&
         s.saved.preset == 2);
  httpd_req_t req = {0};
  assert(software_eq_api_get_handler(&req) == ESP_OK);
  answer = cJSON_Parse(response_body);
  assert(cJSON_GetArraySize(field(answer, "presets")) == 5);
  assert(cJSON_GetArraySize(field(answer, "coefficients")) == 15);
  assert(field(answer, "timing"));
  cJSON_Delete(answer);
  assert(software_eq_acquire(client, s.revision, token) == ESP_OK);
  stale_write = true;
  assert(software_eq_save(token, 1, &custom) == ESP_FAIL);
  stale_write = false;
  assert(software_eq_get_status(&s) == ESP_OK && s.saved.preset == 2 &&
         !s.preview);
  puts("Software EQ service/API passed: leases, ordered previews, durable save "
       "failures, rollback, rate mailbox, fade coalescing, timing and "
       "fragmented HTTP.");
  return 0;
}
