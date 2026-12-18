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
typedef enum {
  LED_RECOVERY_OFF,
  LED_RECOVERY_WARNING,
  LED_RECOVERY_ERASING,
  LED_RECOVERY_FAILED
} led_recovery_t;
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
static bool s_authorization_fault;
static unsigned s_user_lights_enabled = 1;
#define __atomic_load_n(p, o)       (*(p))
#define __atomic_fetch_xor(p, v, o) (*(p) ^= (v))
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
#include "led_toggle_under_test.inc"

static void test_button_feedback(cube_indicator_state_t *state) {
  offset = 0;
  s_brightness = 100;
  s_runtime_limit = 100;
  rgb_led_set_mode(LED_STEADY);
  rgb_led_set_color(0, 0, 100);
  cube_rgb_refresh(state);
  uint8_t indicators[4][3];
  memcpy(indicators, &transmitted[1], sizeof(indicators));
  unsigned before = refreshes;
  led_button_feedback();
  assert(refreshes == before); /* The caller never transmits a second frame. */
  cube_rgb_refresh(state);
  int64_t start = now_us;
  assert(!transmitted[0][0] && !transmitted[0][1] && !transmitted[0][2]);
  now_us = start + 250000;
  cube_rgb_refresh(state);
  assert(transmitted[0][2] == 50);
  assert(!memcmp(indicators, &transmitted[1], sizeof(indicators)));
  rgb_led_set_color(0, 0,
                    60); /* Live playback state is not frozen by feedback. */
  cube_rgb_refresh(state);
  assert(transmitted[0][2] == 30);
  now_us = start + 500000;
  cube_rgb_refresh(state);
  assert(transmitted[0][2] == 60 && !s_feedback_active);

  rgb_led_set_mode(LED_VU);
  rgb_led_set_vu(.5f, .1f);
  cube_rgb_refresh(state);
  unsigned hue = transmitted[0][0], saturation = transmitted[0][1];
  led_button_feedback();
  cube_rgb_refresh(state);
  start = now_us;
  assert(transmitted[0][0] == hue && transmitted[0][1] == saturation &&
         !transmitted[0][2]);
  now_us = start + 250000;
  cube_rgb_refresh(state);
  assert(transmitted[0][2] == 25);
  led_button_feedback(); /* Repeated gestures restart the fade cleanly. */
  cube_rgb_refresh(state);
  assert(!transmitted[0][2]);
  now_us += 500000;
  cube_rgb_refresh(state);
  assert(transmitted[0][2] == 50);

  rgb_led_set_mode(LED_OFF);
  cube_rgb_refresh(state);
  led_button_feedback();
  cube_rgb_refresh(state);
  start = now_us;
  assert(transmitted[0][0] == 100 && transmitted[0][1] == 100 &&
         transmitted[0][2] == 100);
  now_us = start + 250000;
  cube_rgb_refresh(state);
  assert(transmitted[0][0] == 50 && transmitted[0][1] == 50 &&
         transmitted[0][2] == 50);
  now_us = start + 500000;
  cube_rgb_refresh(state);
  assert(!transmitted[0][0] && !transmitted[0][1] && !transmitted[0][2]);

  rgb_led_set_mode(LED_STEADY);
  rgb_led_set_color(0, 0, 100);
  led_toggle_lights();
  cube_rgb_refresh(state);
  led_button_feedback();
  cube_rgb_refresh(state);
  start = now_us;
  assert(transmitted[0][0] == 100 && !led_lights_enabled());
  for (unsigned i = 1; i < 5; ++i)
    assert(!transmitted[i][0] && !transmitted[i][1] && !transmitted[i][2]);
  s_brightness = 20; /* A changed saved/night limit affects the live fade. */
  now_us = start + 250000;
  cube_rgb_refresh(state);
  assert(transmitted[0][0] == 10);
  now_us = start + 500000;
  cube_rgb_refresh(state);
  assert(!transmitted[0][0] && !transmitted[0][1] && !transmitted[0][2]);
  led_button_feedback();
  cube_rgb_refresh(state);
  assert(s_feedback_active);
  led_button_feedback();
  led_toggle_lights(); /* Light switching cancels queued and active feedback. */
  cube_rgb_refresh(state);
  assert(!s_feedback_active && transmitted[0][2] == 100);
  rgb_led_set_mode(LED_OFF);
  cube_rgb_refresh(state);
  s_brightness = 0;
  led_button_feedback();
  cube_rgb_refresh(state);
  assert(!transmitted[0][0] && !transmitted[0][1] && !transmitted[0][2]);
  s_brightness = 100;
  s_led_power_save = true;
  led_button_feedback();
  cube_rgb_refresh(state);
  assert(!transmitted[0][0] && !transmitted[0][1] && !transmitted[0][2]);
  s_led_power_save = false;
  now_us += 500000;
  cube_rgb_refresh(state);
}

int main(void) {
  rgb_led_init();
  assert(timer_period == 33333 && timer_config.skip_unhandled_events);
  cube_indicator_state_t state = {.boot_complete = true};
  rgb_led_set_mode(LED_VU);
  rgb_led_set_vu(.5f, .1f);
  assert(refreshes == 0); /* Producers only update memory. */
  cube_rgb_refresh(&state);
  assert(refreshes == 1 && transmitted[0][2] == 127);
  assert(transmitted[3][0] == 20 && transmitted[4][0] == 20);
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
  assert(refreshes == 4 && transmitted[0][2] == 0 && transmitted[4][0] == 20);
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
  rgb_led_set_mode(LED_VU);
  rgb_led_set_vu(.5f, .1f);
  assert(led_lights_enabled());
  led_toggle_lights();
  assert(!led_lights_enabled());
  cube_rgb_refresh(&state);
  for (unsigned i = 0; i < 5; ++i)
    assert(!transmitted[i][0] && !transmitted[i][1] && !transmitted[i][2]);
  s_indicator_brightness = 100;
  s_brightness = 90;
  s_runtime_limit = 20;
  rgb_led_set_vu(1, 0);
  cube_rgb_refresh(&state);
  for (unsigned i = 0; i < 5; ++i)
    assert(!transmitted[i][0] && !transmitted[i][1] && !transmitted[i][2]);
  led_toggle_lights();
  assert(led_lights_enabled());
  cube_rgb_refresh(&state);
  assert(transmitted[0][2] == 90 && transmitted[4][0] == 27);
  test_button_feedback(&state);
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
  refresh_error = 0;
  /* Recovery overrides every limit and the runtime light switch, including
   * LOGO, but is sent only by the original whole-strip 30 Hz renderer. */
  s_indicator_brightness = s_brightness = s_runtime_limit = 0;
  s_led_power_save = true;
  if (led_lights_enabled())
    led_toggle_lights();
  led_recovery_set(LED_RECOVERY_WARNING);
  int64_t warning_start = now_us;
  assert(!led_recovery_visible(LED_RECOVERY_WARNING));
  const unsigned times[] = {0, 499999, 500000, 999999, 1000000};
  for (unsigned t = 0; t < 5; ++t) {
    now_us = warning_start + times[t];
    led_recovery_set(
        LED_RECOVERY_WARNING); /* Repeated samples do not rephase. */
    cube_rgb_refresh(&state);
    for (unsigned i = 0; i < 5; ++i) {
      assert(transmitted[i][0] == (t < 2 || t == 4 ? 255 : 0));
      assert(!transmitted[i][1] && !transmitted[i][2]);
    }
  }
  led_recovery_set(LED_RECOVERY_ERASING);
  block_lock = true;
  cube_rgb_refresh(&state);
  assert(!led_recovery_visible(LED_RECOVERY_ERASING));
  block_lock = false;
  cube_rgb_refresh(&state);
  assert(led_recovery_visible(LED_RECOVERY_ERASING));
  for (unsigned i = 0; i < 5; ++i)
    assert(transmitted[i][0] == 255 && transmitted[i][1] == 255 &&
           !transmitted[i][2]);
  led_recovery_set(LED_RECOVERY_OFF);
  cube_rgb_refresh(&state);
  for (unsigned i = 0; i < 5; ++i)
    assert(!transmitted[i][0] && !transmitted[i][1] && !transmitted[i][2]);
  puts("Cube RGB: button fades, single 30 Hz sender, DMA full frame, delayed "
       "VU, status "
       "isolation and missed tick coalescing passed");
  return 0;
}
