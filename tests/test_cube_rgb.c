#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <setjmp.h>
#include "software_eq_host/math_compat.h"
#ifdef __TINYC__
#define cosf(value) ((float)cos((double)(value)))
#define _Static_assert(condition, message) \
  typedef char host_static_assert[(condition) ? 1 : -1]
#endif
#include "../main/products/anyplay_cube/indicator_colors.c"
#include "../main/products/anyplay_cube/logo_delay.c"

#define CONFIG_PRODUCT_ANYPLAY_CUBE       1
#define CONFIG_LED_RGB_GPIO               48
#define SETTINGS_AUDIO_SYNC_OFFSET_MAX_MS 1000
#define ESP_OK                            0
#define pdTRUE                            1
#define pdPASS                            1
#define portMAX_DELAY                     UINT32_MAX
#define portMUX_INITIALIZER_UNLOCKED      0
#define portENTER_CRITICAL(mux)           ((void)(mux))
#define portEXIT_CRITICAL(mux)            ((void)(mux))
#define ESP_LOGI(...)                     ((void)0)
#define ESP_LOGW(...)                     (++warnings)
#define ESP_LOGE(...)                     assert(!"RGB initialization failed")
#define LED_MODEL_WS2812                  0
#define RMT_CLK_SRC_DEFAULT               0
typedef int esp_err_t, portMUX_TYPE;
typedef void *SemaphoreHandle_t, *TaskHandle_t, *esp_timer_handle_t,
    *led_strip_handle_t;
typedef enum { LED_OFF, LED_STEADY, LED_VU } led_mode_t;
typedef struct {
  int strip_gpio_num, max_leds, led_model;
  struct {
    bool invert_out;
  } flags;
} led_strip_config_t;
typedef struct {
  int clk_src, resolution_hz, mem_block_symbols;
  struct {
    bool with_dma;
  } flags;
} led_strip_rmt_config_t;
typedef struct {
  void (*callback)(void *);
  const char *name;
  bool skip_unhandled_events;
} esp_timer_create_args_t;
static uint8_t s_brightness = 255, s_indicator_brightness = 38,
               s_runtime_limit = 100;
static bool s_led_power_save, locked, block_lock;
static uint8_t pixels[5][3], transmitted[5][3];
static unsigned refreshes, notifications, warnings;
static int64_t now_us;
static int32_t offset;
static int refresh_error;
static esp_timer_create_args_t timer_config;
static uint64_t timer_period;
static jmp_buf task_exit;
static unsigned task_frames;

static int32_t settings_get_audio_sync_offset_ms(void) {
  return offset;
}
static int64_t esp_timer_get_time(void) {
  return now_us;
}
void cube_indicators_snapshot(cube_indicator_state_t *state) {
  state->boot_complete = true;
}
static SemaphoreHandle_t xSemaphoreCreateMutex(void) {
  return (void *)1;
}
static int xSemaphoreTake(SemaphoreHandle_t handle, unsigned wait) {
  assert(handle && wait == 0);
  if (locked || block_lock)
    return 0;
  locked = true;
  return pdTRUE;
}
static void xSemaphoreGive(SemaphoreHandle_t handle) {
  assert(handle && locked);
  locked = false;
}
static void xTaskNotifyGive(TaskHandle_t task) {
  assert(task);
  ++notifications;
}
static unsigned ulTaskNotifyTake(int clear, unsigned wait) {
  assert(clear == pdTRUE && wait == portMAX_DELAY);
  if (!notifications)
    longjmp(task_exit, 1);
  unsigned count = notifications;
  notifications = 0;
  ++task_frames;
  return count;
}
static int xTaskCreate(void (*task)(void *), const char *name, unsigned stack,
                       void *args, unsigned priority, TaskHandle_t *handle) {
  (void)task;
  (void)name;
  (void)stack;
  (void)args;
  (void)priority;
  *handle = (void *)2;
  return pdPASS;
}
static int esp_timer_create(const esp_timer_create_args_t *config,
                            esp_timer_handle_t *handle) {
  timer_config = *config;
  *handle = (void *)3;
  return ESP_OK;
}
static int esp_timer_start_periodic(esp_timer_handle_t handle,
                                    uint64_t period) {
  assert(handle);
  timer_period = period;
  return ESP_OK;
}
static int led_strip_new_rmt_device(const led_strip_config_t *strip,
                                    const led_strip_rmt_config_t *rmt,
                                    led_strip_handle_t *handle) {
  assert(strip->max_leds == 5 && strip->strip_gpio_num == 48);
  assert(rmt->flags.with_dma && rmt->mem_block_symbols / 2 >= 5 * 24 + 2);
  *handle = (void *)4;
  return ESP_OK;
}
static int led_strip_set_pixel(led_strip_handle_t handle, unsigned i,
                               unsigned r, unsigned g, unsigned b) {
  assert(handle && locked && i < 5);
  pixels[i][0] = r;
  pixels[i][1] = g;
  pixels[i][2] = b;
  return ESP_OK;
}
static int led_strip_set_pixel_hsv(led_strip_handle_t handle, unsigned i,
                                   unsigned h, unsigned s, unsigned v) {
  /* Record HSV in slots to inspect energy/brightness without duplicating
   * conversion. */
  return led_strip_set_pixel(handle, i, h, s, v);
}
static int led_strip_refresh(led_strip_handle_t handle) {
  assert(handle && locked);
  ++refreshes;
  memcpy(transmitted, pixels, sizeof(pixels));
  return refresh_error;
}
static int led_strip_clear(led_strip_handle_t handle) {
  assert(handle);
  memset(pixels, 0, sizeof(pixels));
  return ESP_OK;
}
#include "led_rgb_under_test.inc"

int main(void) {
  rgb_led_init();
  assert(timer_period == 33333 && timer_config.skip_unhandled_events);
  cube_indicator_state_t state = {.boot_complete = true};
  rgb_led_set_mode(LED_VU);
  rgb_led_set_vu(.5f, .1f);
  assert(refreshes == 0); /* Producers only update memory. */
  cube_rgb_refresh(&state);
  assert(refreshes == 1 && transmitted[0][2] == 127);
  assert(transmitted[3][0] == 38 && transmitted[4][0] == 38);
  offset = -100;
  logo_delay_configure(&s_logo_delay, offset);
  logo_delay_push(&s_logo_delay, now_us, 1, 0);
  now_us = 99999;
  cube_rgb_refresh(&state);
  assert(refreshes == 2 && transmitted[0][2] == 127);
  now_us = 100000;
  cube_rgb_refresh(&state);
  assert(refreshes == 3 && transmitted[0][2] == 255);
  logo_delay_push(&s_logo_delay, now_us, 0, 0);
  now_us += 100000;
  cube_rgb_refresh(&state);
  assert(refreshes == 4 && transmitted[0][2] == 0 && transmitted[4][0] == 38);
  rgb_led_set_color(1, 2, 3);
  rgb_led_clear();
  assert(refreshes == 4);
  block_lock = true;
  rgb_led_set_vu(1, 0);
  cube_rgb_refresh(&state);
  assert(refreshes == 4);
  block_lock = false;
  rgb_led_set_mode(LED_STEADY);
  rgb_led_set_color(0, 0, 20);
  cube_rgb_refresh(&state);
  assert(refreshes == 5 && transmitted[0][2] == 20);
  s_led_power_save = true;
  rgb_led_set_mode(LED_OFF);
  cube_rgb_refresh(&state);
  for (unsigned i = 0; i < 5; ++i)
    assert(!transmitted[i][0] && !transmitted[i][1] && !transmitted[i][2]);
  s_led_power_save = false;
  offset = 0;
  unsigned before = refreshes;
  for (unsigned i = 0; i < 3; ++i)
    timer_config.callback(NULL);
  if (!setjmp(task_exit))
    cube_indicator_task(NULL);
  assert(task_frames == 1 && refreshes == before + 1 && notifications == 0);
  refresh_error = -1;
  cube_rgb_refresh(&state);
  assert(warnings == 1);
  puts("Cube RGB: single 30 Hz sender, DMA full frame, delayed VU, status "
       "isolation and missed tick coalescing passed");
  return 0;
}
