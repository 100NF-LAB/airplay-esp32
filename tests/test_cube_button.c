#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define __atomic_load_n(p, o)     (*(p))
#define __atomic_store_n(p, v, o) (*(p) = (v))
#include "../main/products/anyplay_cube/button_config.c"
#include "../main/products/anyplay_cube/button.c"
#include "../main/products/anyplay_cube/button_gesture.c"

static uint8_t stored[4];
static bool exists;
static int storage_error, source, calls[12];
static bool remote, calibration;
static unsigned submissions;
static char submitted[40];
static const char *request;
static size_t consumed;
static char response[512], response_status[64];
static uint64_t clock_ms;
static jmp_buf input_done;
struct host_queue {
  unsigned count, capacity, attempts, drops;
  cube_button_event_t event[8];
};
static struct host_queue queue;
static bool running_actions;
static unsigned feedback_calls, restart_delay, factory_calls;
static unsigned input_finish_ms = 6500;
static bool recovery_input;
void led_recovery_set(led_recovery_t mode) {
  (void)mode;
}
esp_err_t cube_factory_reset(void) {
  ++factory_calls;
  return ESP_FAIL;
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
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out,
                       size_t *size) {
  (void)h;
  assert(!strcmp(key, "cube_btn"));
  if (storage_error == 4)
    return ESP_FAIL;
  if (!exists)
    return ESP_ERR_NVS_NOT_FOUND;
  assert(*size >= 4);
  memcpy(out, stored, 4);
  *size = 4;
  return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *in,
                       size_t size) {
  (void)h;
  assert(!strcmp(key, "cube_btn") && size == 4);
  if (storage_error == 2)
    return ESP_FAIL;
  memcpy(stored, in, 4);
  exists = true;
  return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h) {
  (void)h;
  return storage_error == 3 ? ESP_FAIL : ESP_OK;
}
int httpd_req_recv(httpd_req_t *req, char *out, size_t size) {
  (void)req;
  size_t left = strlen(request) - consumed;
  if (!left)
    return 0;
  if (size > 5)
    size = 5;
  if (size > left)
    size = left;
  memcpy(out, request + consumed, size);
  consumed += size;
  return size;
}
esp_err_t httpd_resp_set_status(httpd_req_t *req, const char *status) {
  (void)req;
  strcpy(response_status, status);
  return ESP_OK;
}
esp_err_t httpd_resp_set_type(httpd_req_t *req, const char *value) {
  (void)req;
  (void)value;
  return ESP_OK;
}
esp_err_t httpd_resp_set_hdr(httpd_req_t *req, const char *key,
                             const char *value) {
  (void)req;
  (void)key;
  (void)value;
  return ESP_OK;
}
esp_err_t httpd_resp_send(httpd_req_t *req, const char *body, ssize_t len) {
  (void)req;
  (void)len;
  strcpy(response, body);
  return ESP_OK;
}
esp_err_t httpd_resp_send_500(httpd_req_t *req) {
  return httpd_resp_set_status(req, "500 Internal Server Error");
}
playback_source_t playback_control_get_source(void) {
  return source;
}
bool dacp_is_active(void) {
  return remote;
}
void playback_control_toggle_mute(void) {
  ++calls[CUBE_BUTTON_MUTE];
}
void playback_control_play_pause(void) {
  ++calls[CUBE_BUTTON_PLAY_PAUSE];
}
void playback_control_next(void) {
  ++calls[CUBE_BUTTON_NEXT];
}
void playback_control_prev(void) {
  ++calls[CUBE_BUTTON_PREV];
}
void playback_control_volume_up(void) {
  ++calls[CUBE_BUTTON_VOLUME_UP];
}
void playback_control_volume_down(void) {
  ++calls[CUBE_BUTTON_VOLUME_DOWN];
}
void led_toggle_lights(void) {
  ++calls[CUBE_BUTTON_LIGHTS];
}
void led_button_feedback(void) {
  ++feedback_calls;
}
void vTaskDelay(TickType_t ticks) {
  restart_delay += ticks;
}
void esp_restart(void) {
  ++calls[CUBE_BUTTON_RESTART];
}
bool cube_calibration_active(void) {
  return calibration;
}
esp_err_t bt_uart_submit(const char *action, const cJSON *args,
                         uint32_t *operation) {
  assert(!args);
  strcpy(submitted, action);
  *operation = ++submissions;
  return ESP_OK;
}
int64_t esp_timer_get_time(void) {
  return clock_ms * 1000;
}
TickType_t xTaskGetTickCount(void) {
  return clock_ms;
}
void vTaskDelayUntil(TickType_t *tick, TickType_t period) {
  assert(period == 10);
  *tick += period;
  clock_ms = *tick;
  if (clock_ms >= input_finish_ms)
    longjmp(input_done, 1);
}
int xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg,
                unsigned priority, TaskHandle_t *handle) {
  (void)fn;
  (void)name;
  (void)stack;
  (void)arg;
  (void)priority;
  *handle = (void *)1;
  return pdPASS;
}
void vTaskDelete(void *handle) {
  (void)handle;
}
int gpio_config(const gpio_config_t *config) {
  assert(config->pin_bit_mask == (1ULL << CONFIG_CUBE_BUTTON_GPIO) &&
         config->pull_up_en && config->mode == GPIO_MODE_INPUT &&
         config->intr_type == GPIO_INTR_DISABLE);
  return ESP_OK;
}
int gpio_get_level(int pin) {
  assert(pin == CONFIG_CUBE_BUTTON_GPIO);
  if (recovery_input)
    return !(clock_ms >= 100 && clock_ms < 12000);
  return !((clock_ms >= 100 && clock_ms < 200) ||
           (clock_ms >= 1000 && clock_ms < 1100) ||
           (clock_ms >= 2000 && clock_ms < 6000));
}
QueueHandle_t xQueueCreate(unsigned capacity, unsigned size) {
  assert(size == sizeof(cube_button_event_t) && capacity == 8);
  queue = (struct host_queue){.capacity = capacity};
  return &queue;
}
int xQueueSend(QueueHandle_t q, const void *value, TickType_t wait) {
  assert(wait == 0);
  ++q->attempts;
  if (q->count == q->capacity) {
    ++q->drops;
    return pdFALSE;
  }
  q->event[q->count++] = *(const cube_button_event_t *)value;
  return pdTRUE;
}
int xQueueReceive(QueueHandle_t q, void *out, TickType_t wait) {
  (void)wait;
  if (!q->count) {
    if (!wait)
      return pdFALSE;
    assert(running_actions);
    longjmp(input_done, 1);
  }
  *(cube_button_event_t *)out = q->event[--q->count];
  return pdTRUE;
}
void vQueueDelete(QueueHandle_t q) {
  (void)q;
}
static void post(const char *body, unsigned status) {
  request = body;
  consumed = 0;
  httpd_req_t req = {.content_len = strlen(body)};
  cube_button_post_handler(&req);
  assert(atoi(response_status) == status);
}
int main(void) {
  assert(cube_button_config_init() == ESP_OK);
  cube_button_mapping_t mapping = cube_button_config_snapshot();
  assert(mapping.action[0] == CUBE_BUTTON_MUTE &&
         mapping.action[1] == CUBE_BUTTON_LIGHTS &&
         mapping.action[2] == CUBE_BUTTON_RECONNECT);
  for (unsigned i = 0; i < CUBE_BUTTON_ACTION_COUNT; ++i)
    assert(cube_button_action_parse(cube_button_action_name(i)) == (int)i);
  post("{\"single_click\":\"next_track\"}", 200);
  loaded = false;
  assert(cube_button_config_get(&mapping) == ESP_OK &&
         mapping.action[0] == CUBE_BUTTON_NEXT &&
         mapping.action[1] == CUBE_BUTTON_LIGHTS);
  const char *bad[] = {
      "{}",
      "[1]",
      "null",
      "{\"single_click\":false}",
      "{\"single_click\":\"bad\"}",
      "{\"gpio\":0}",
      "{\"single_click\":\"none\",\"single_click\":\"restart\"}",
      "{\"long_press\":\"restart\"} trailing"};
  for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
    post(bad[i], 400);
  mapping.action[0] = CUBE_BUTTON_RESTART;
  for (int failure = 1; failure <= 4; ++failure) {
    storage_error = failure;
    esp_err_t err = cube_button_config_set(&mapping);
    assert(err != ESP_OK);
    storage_error = 0;
    assert(cube_button_config_get(&mapping) == ESP_OK);
    mapping.action[0] = mapping.action[0] == CUBE_BUTTON_RESTART
                            ? CUBE_BUTTON_NEXT
                            : CUBE_BUTTON_RESTART;
  }
  mapping = (cube_button_mapping_t)CUBE_BUTTON_DEFAULT_MAPPING;
  assert(cube_button_config_set(&mapping) == ESP_OK);
  uint32_t operation;
  source = PLAYBACK_SOURCE_NONE;
  assert(cube_button_dispatch(CUBE_BUTTON_MUTE, &operation) ==
         ESP_ERR_INVALID_STATE);
  assert(!calls[CUBE_BUTTON_MUTE]);
  source = PLAYBACK_SOURCE_AIRPLAY;
  assert(cube_button_dispatch(CUBE_BUTTON_MUTE, &operation) == ESP_OK &&
         calls[CUBE_BUTTON_MUTE] == 1);
  assert(cube_button_dispatch(CUBE_BUTTON_PLAY_PAUSE, &operation) == ESP_OK);
  assert(cube_button_dispatch(CUBE_BUTTON_NEXT, &operation) ==
         ESP_ERR_NOT_SUPPORTED);
  remote = true;
  for (unsigned i = CUBE_BUTTON_NEXT; i <= CUBE_BUTTON_VOLUME_DOWN; ++i)
    assert(cube_button_dispatch(i, &operation) == ESP_OK && calls[i] == 1);
  assert(cube_button_dispatch(CUBE_BUTTON_LIGHTS, &operation) == ESP_OK &&
         calls[CUBE_BUTTON_LIGHTS] == 1);
  unsigned before_feedback = feedback_calls;
  assert(cube_button_dispatch(CUBE_BUTTON_LIGHTS, &operation) == ESP_OK);
  assert(cube_button_dispatch(CUBE_BUTTON_NONE, &operation) == ESP_OK);
  assert(feedback_calls == before_feedback);
  assert(cube_button_dispatch(CUBE_BUTTON_RESTART, &operation) == ESP_OK &&
         calls[CUBE_BUTTON_RESTART] == 1);
  assert(feedback_calls == before_feedback + 1 && restart_delay == 550);
  calibration = true;
  assert(cube_button_dispatch(CUBE_BUTTON_RECONNECT, &operation) ==
             ESP_ERR_INVALID_STATE &&
         !submissions);
  calibration = false;
  assert(cube_button_dispatch(CUBE_BUTTON_RECONNECT, &operation) == ESP_OK &&
         !strcmp(submitted, "reconnect_last"));
  assert(cube_button_dispatch(CUBE_BUTTON_KEEP_AWAKE, &operation) == ESP_OK &&
         !strcmp(submitted, "keep_awake.toggle"));
  assert(cube_button_dispatch(CUBE_BUTTON_DISCONNECT, &operation) == ESP_OK &&
         !strcmp(submitted, "bt.disconnect"));
  assert(cube_button_init() == ESP_OK);
  queue.capacity = 1;
  if (!setjmp(input_done))
    input_task(NULL);
  assert(queue.attempts == 3 && queue.drops == 2 && queue.count == 1);
  assert(!calls[CUBE_BUTTON_RECONNECT]);
  running_actions = true;
  if (!setjmp(input_done))
    action_task(NULL);
  assert(calls[CUBE_BUTTON_MUTE] == 2);
  /* A saturated normal queue cannot discard or delay the reset latch. */
  recovery_input = true;
  input_finish_ms = 12500;
  clock_ms = 0;
  queue.count = queue.capacity = 1;
  queue.event[0] = (cube_button_event_t){0, CUBE_BUTTON_RESTART};
  if (!setjmp(input_done))
    input_task(NULL);
  assert(recovery_requested && !factory_calls);
  unsigned previous_restarts = calls[CUBE_BUTTON_RESTART];
  if (!setjmp(input_done))
    action_task(NULL);
  assert(factory_calls == 1 && !recovery_requested && queue.count == 0);
  assert(calls[CUBE_BUTTON_RESTART] == previous_restarts);
  puts("Cube button: NVS, strict fragmented API, dispatch, BOOT, input queue "
       "overflow and independent action worker passed");
  return 0;
}
