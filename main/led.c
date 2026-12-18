// SPDX-FileCopyrightText: 2026 airplay-esp32 contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "led.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "playback_events.h"
#include "settings.h"
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
#include "indicators.h"
#include "logo_delay.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#endif

#if CONFIG_LED_STATUS_GPIO >= 0 || CONFIG_LED_ERROR_GPIO >= 0
#include "driver/ledc.h"
#endif

#include <math.h>

// Convert Kconfig boolean values to C macros
#ifdef CONFIG_LED_STATUS_INVERT
#define LED_STATUS_INVERT_VAL 1
#else
#define LED_STATUS_INVERT_VAL 0
#endif

#ifdef CONFIG_LED_ERROR_INVERT
#define LED_ERROR_INVERT_VAL 1
#else
#define LED_ERROR_INVERT_VAL 0
#endif

static const char *TAG = "led";

// Base brightness (0–255): Cube LOGO, all LED types on other products.
// Loaded from NVS in led_init(); updated by led_set_brightness().
static uint8_t s_brightness = CONFIG_LED_STATUS_BRIGHTNESS;
static uint8_t s_user_brightness = CONFIG_LED_STATUS_BRIGHTNESS;
static bool s_authorization_fault;
void led_set_authorization_fault(bool enabled) {
  __atomic_store_n(&s_authorization_fault, enabled, __ATOMIC_RELEASE);
}
static uint8_t s_runtime_limit = 100;
static bool s_initialized;
static bool s_led_power_save = false;
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
static uint8_t s_indicator_brightness = SETTINGS_DEFAULT_INDICATOR_BRIGHTNESS;
static unsigned s_user_lights_enabled = 1;
#endif

// ============================================================================
// Configuration helpers - map Kconfig to led_mode_t
// ============================================================================

static led_mode_t get_status_mode_playing(void) {
#if defined(CONFIG_LED_STATUS_PLAYING_VU)
  return LED_VU;
#elif defined(CONFIG_LED_STATUS_PLAYING_BLINK_FAST)
  return LED_BLINK_FAST;
#else
  return LED_STEADY;
#endif
}

static led_mode_t get_status_mode_paused(void) {
#if defined(CONFIG_LED_STATUS_PAUSED_OFF)
  return LED_OFF;
#elif defined(CONFIG_LED_STATUS_PAUSED_STEADY)
  return LED_STEADY;
#elif defined(CONFIG_LED_STATUS_PAUSED_BLINK_SLOW)
  return LED_BLINK_SLOW;
#else
  return LED_BLINK_MEDIUM;
#endif
}

static led_mode_t get_status_mode_standby(void) {
#if defined(CONFIG_LED_STATUS_STANDBY_OFF)
  return LED_OFF;
#elif defined(CONFIG_LED_STATUS_STANDBY_BLINK_MEDIUM)
  return LED_BLINK_MEDIUM;
#else
  return LED_BLINK_SLOW;
#endif
}

static led_mode_t get_rgb_mode_playing(void) {
#if defined(CONFIG_LED_RGB_PLAYING_OFF)
  return LED_OFF;
#elif defined(CONFIG_LED_RGB_PLAYING_STEADY)
  return LED_STEADY;
#else
  return LED_VU;
#endif
}

static led_mode_t get_rgb_mode_paused(void) {
#if defined(CONFIG_LED_RGB_PAUSED_OFF)
  return LED_OFF;
#else
  return LED_STEADY;
#endif
}

static led_mode_t get_rgb_mode_standby(void) {
#if defined(CONFIG_LED_RGB_STANDBY_STEADY)
  return LED_STEADY;
#else
  return LED_OFF;
#endif
}

// ============================================================================
// Status LED (single color via LEDC PWM)
// ============================================================================

#if CONFIG_LED_STATUS_GPIO >= 0

#define STATUS_LED_CHANNEL LEDC_CHANNEL_0
#define STATUS_LED_TIMER   LEDC_TIMER_0

static led_mode_t s_status_mode = LED_OFF;
static TimerHandle_t s_status_timer = NULL;
static bool s_status_on = false;
static uint8_t s_status_duty = CONFIG_LED_STATUS_BRIGHTNESS;

static void status_led_set_duty(uint8_t duty) {
  ledc_set_duty(LEDC_LOW_SPEED_MODE, STATUS_LED_CHANNEL, duty);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, STATUS_LED_CHANNEL);
  ESP_LOGV(TAG, "Status LED duty set to %d", duty);
}

static void status_timer_cb(TimerHandle_t xTimer) {
  (void)xTimer;
  s_status_on = !s_status_on;
  status_led_set_duty(s_status_on ? s_status_duty : 0);
  ESP_LOGD(TAG, "Status LED timer: mode=%d, state=%s", s_status_mode,
           s_status_on ? "ON" : "OFF");

  uint32_t period_ms;
  switch (s_status_mode) {
  case LED_BLINK_SLOW:
    period_ms = s_status_on ? 100 : 2500;
    break;
  case LED_BLINK_MEDIUM:
    period_ms = 500;
    break;
  case LED_BLINK_FAST:
    period_ms = 250;
    break;
  default:
    return;
  }

  TickType_t ticks = pdMS_TO_TICKS(period_ms);
  if (ticks == 0) {
    ticks = 1;
  }
  BaseType_t ret = xTimerChangePeriod(s_status_timer, ticks, 10);
  if (ret != pdPASS) {
    ESP_LOGW(TAG, "Failed to change timer period: %d", ret);
  }
}

static void status_led_init(void) {
  s_status_duty = s_brightness;

  ledc_timer_config_t timer_cfg = {
      .speed_mode = LEDC_LOW_SPEED_MODE,
      .timer_num = STATUS_LED_TIMER,
      .duty_resolution = LEDC_TIMER_8_BIT,
      .freq_hz = 1000,
      .clk_cfg = LEDC_AUTO_CLK,
  };
  if (ledc_timer_config(&timer_cfg) != ESP_OK) {
    ESP_LOGE(TAG, "Status LED timer init failed");
    return;
  }

  ledc_channel_config_t ch_cfg = {
      .speed_mode = LEDC_LOW_SPEED_MODE,
      .channel = STATUS_LED_CHANNEL,
      .timer_sel = STATUS_LED_TIMER,
      .intr_type = LEDC_INTR_DISABLE,
      .gpio_num = CONFIG_LED_STATUS_GPIO,
      .duty = 0,
      .hpoint = 0,
      .flags = {.output_invert = LED_STATUS_INVERT_VAL},
  };
  if (ledc_channel_config(&ch_cfg) != ESP_OK) {
    ESP_LOGE(TAG, "Status LED channel init failed");
    return;
  }

  // Explicitly apply initial duty (off)
  ledc_set_duty(LEDC_LOW_SPEED_MODE, STATUS_LED_CHANNEL, 0);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, STATUS_LED_CHANNEL);

  s_status_timer = xTimerCreate("status_led", pdMS_TO_TICKS(500), pdFALSE, NULL,
                                status_timer_cb);
  if (s_status_timer == NULL) {
    ESP_LOGE(TAG, "Failed to create status LED timer");
    return;
  }

  ESP_LOGI(TAG, "Status LED initialized on GPIO %d", CONFIG_LED_STATUS_GPIO);
}

static void status_led_set_mode(led_mode_t mode) {
  if (mode == s_status_mode) {
    return;
  }
  ESP_LOGD(TAG, "Status LED mode change: %d -> %d", s_status_mode, mode);
  s_status_mode = mode;

  if (s_status_timer && xTimerIsTimerActive(s_status_timer)) {
    BaseType_t ret = xTimerStop(s_status_timer, 10);
    if (ret != pdPASS) {
      ESP_LOGW(TAG, "Failed to stop status LED timer: %d", ret);
    }
  }

  switch (mode) {
  case LED_OFF:
    ESP_LOGD(TAG, "Status LED: OFF");
    status_led_set_duty(0);
    break;
  case LED_STEADY:
    ESP_LOGD(TAG, "Status LED: STEADY (duty=%d)", s_status_duty);
    status_led_set_duty(s_status_duty);
    break;
  case LED_BLINK_SLOW:
  case LED_BLINK_MEDIUM:
  case LED_BLINK_FAST:
    // Reset state and turn LED on for first blink cycle
    s_status_on =
        false; // Will be toggled to true immediately in first timer callback
    if (!s_status_timer) {
      ESP_LOGE(TAG, "Status LED timer not initialized!");
      break;
    }
    BaseType_t ret = xTimerStart(s_status_timer, 10);
    if (ret != pdPASS) {
      ESP_LOGE(TAG, "Failed to start status LED timer: %d", ret);
    } else {
      ESP_LOGD(TAG, "Status LED: BLINK mode %d started", mode);
      // Immediately trigger first state to avoid initial delay
      status_timer_cb(s_status_timer);
    }
    break;
  case LED_VU:
    ESP_LOGD(TAG, "Status LED: VU mode (initial OFF)");
    // Initialize to OFF, will be updated by led_audio_feed()
    status_led_set_duty(0);
    break;
  }
}

static void status_led_set_vu(float norm) {
  if (s_status_mode != LED_VU) {
    return;
  }
  uint8_t duty = (uint8_t)(norm * (float)s_status_duty);
  status_led_set_duty(duty);
}

#else
static void status_led_init(void) {
}
static void status_led_set_mode(led_mode_t mode) {
  (void)mode;
}
static void status_led_set_vu(float norm) {
  (void)norm;
}
#endif

// ============================================================================
// Error LED (simple on/off via LEDC)
// ============================================================================

#if CONFIG_LED_ERROR_GPIO >= 0

#define ERROR_LED_CHANNEL LEDC_CHANNEL_1
#define ERROR_LED_TIMER   LEDC_TIMER_1

static void error_led_init(void) {
  ledc_timer_config_t timer_cfg = {
      .speed_mode = LEDC_LOW_SPEED_MODE,
      .timer_num = ERROR_LED_TIMER,
      .duty_resolution = LEDC_TIMER_8_BIT,
      .freq_hz = 1000,
      .clk_cfg = LEDC_AUTO_CLK,
  };
  if (ledc_timer_config(&timer_cfg) != ESP_OK) {
    ESP_LOGE(TAG, "Error LED timer init failed");
    return;
  }

  ledc_channel_config_t ch_cfg = {
      .speed_mode = LEDC_LOW_SPEED_MODE,
      .channel = ERROR_LED_CHANNEL,
      .timer_sel = ERROR_LED_TIMER,
      .intr_type = LEDC_INTR_DISABLE,
      .gpio_num = CONFIG_LED_ERROR_GPIO,
      .duty = 0,
      .hpoint = 0,
      .flags = {.output_invert = LED_ERROR_INVERT_VAL},
  };
  if (ledc_channel_config(&ch_cfg) != ESP_OK) {
    ESP_LOGE(TAG, "Error LED channel init failed");
    return;
  }

  // Explicitly apply initial duty (off)
  ledc_set_duty(LEDC_LOW_SPEED_MODE, ERROR_LED_CHANNEL, 0);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, ERROR_LED_CHANNEL);

  ESP_LOGI(TAG, "Error LED initialized on GPIO %d", CONFIG_LED_ERROR_GPIO);
}

static void error_led_set(bool on) {
  ledc_set_duty(LEDC_LOW_SPEED_MODE, ERROR_LED_CHANNEL, on ? s_brightness : 0);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, ERROR_LED_CHANNEL);
}

#else
static void error_led_init(void) {
}
static void error_led_set(bool on) {
  (void)on;
}
#endif

// ============================================================================
// RGB LED (WS2812 via led_strip)
// ============================================================================

#if CONFIG_LED_RGB_GPIO >= 0

#include "led_strip.h"

static led_strip_handle_t s_rgb_strip = NULL;
static led_mode_t s_rgb_mode = LED_OFF;

#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
static SemaphoreHandle_t s_rgb_lock;
static TaskHandle_t s_rgb_task;
static esp_timer_handle_t s_rgb_timer;
static portMUX_TYPE s_logo_mux = portMUX_INITIALIZER_UNLOCKED;
static logo_delay_t s_logo_delay;
static cube_rgb_t s_cube_logo;
static bool s_cube_logo_hsv;
/* Requests share the audio-envelope mux; animation belongs to the RGB task. */
static bool s_feedback_pending, s_feedback_cancel;
static bool s_feedback_active, s_feedback_from_lit, s_visible_logo_lit;
static int64_t s_feedback_started;
static led_recovery_t s_recovery_mode, s_recovery_visible;
static int64_t s_recovery_started;

void led_recovery_set(led_recovery_t mode) {
  portENTER_CRITICAL(&s_logo_mux);
  if (s_recovery_mode != mode) {
    s_recovery_mode = mode;
    s_recovery_started = esp_timer_get_time();
    s_recovery_visible = LED_RECOVERY_OFF;
    s_feedback_cancel = true;
  }
  portEXIT_CRITICAL(&s_logo_mux);
}

bool led_recovery_visible(led_recovery_t mode) {
  portENTER_CRITICAL(&s_logo_mux);
  bool visible = s_recovery_visible == mode;
  portEXIT_CRITICAL(&s_logo_mux);
  return visible;
}
static void rgb_led_set_vu(float norm, float bass_ratio);
_Static_assert(SETTINGS_AUDIO_SYNC_OFFSET_MAX_MS <= LOGO_DELAY_MAX_MS,
               "LOGO queue must cover the audio sync range");

static uint8_t cube_indicator_brightness(void) {
  uint8_t limit = (uint16_t)s_runtime_limit * 255 / 100;
  uint8_t maximum =
      s_indicator_brightness < limit ? s_indicator_brightness : limit;
  return s_led_power_save ? 0 : maximum;
}

static void cube_rgb_refresh(const cube_indicator_state_t *state) {
  logo_frame_t frame;
  portENTER_CRITICAL(&s_logo_mux);
  logo_delay_configure(&s_logo_delay, settings_get_audio_sync_offset_ms());
  bool due = logo_delay_take(&s_logo_delay, esp_timer_get_time(), &frame);
  portEXIT_CRITICAL(&s_logo_mux);
  if (due)
    rgb_led_set_vu(frame.energy, frame.bass);
  cube_rgb_t colors[4];
  cube_indicator_colors(state, esp_timer_get_time() / 1000,
                        cube_indicator_brightness(), colors);
  if (xSemaphoreTake(s_rgb_lock, 0) == pdTRUE) {
    bool enabled = __atomic_load_n(&s_user_lights_enabled, __ATOMIC_ACQUIRE);
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&s_logo_mux);
    bool pending = s_feedback_pending, cancel = s_feedback_cancel;
    led_recovery_t recovery = s_recovery_mode;
    int64_t recovery_started = s_recovery_started;
    s_feedback_pending = s_feedback_cancel = false;
    portEXIT_CRITICAL(&s_logo_mux);
    if (cancel)
      s_feedback_active = false;
    if (pending) {
      s_feedback_active = true;
      s_feedback_from_lit = enabled && s_visible_logo_lit;
      s_feedback_started = now;
    }
    cube_rgb_t logo = enabled ? s_cube_logo : (cube_rgb_t){0};
    bool hsv = enabled && s_cube_logo_hsv;
    int64_t elapsed = now - s_feedback_started;
    if (s_feedback_active && elapsed >= 500000)
      s_feedback_active = false;
    if (s_feedback_active) {
      if (s_feedback_from_lit) {
        /* Keep the live music colour/envelope underneath the fade-in. */
        if (!hsv) {
          logo.r = (uint32_t)logo.r * elapsed / 500000;
          logo.g = (uint32_t)logo.g * elapsed / 500000;
        }
        logo.b = (uint32_t)logo.b * elapsed / 500000;
      } else {
        /* An unlit LOGO has no visible colour: acknowledge in white, even
         * while the runtime all-lights switch is off. Saved limits still apply.
         */
        uint8_t peak = s_led_power_save ? 0 : s_brightness;
        uint8_t value = (uint32_t)peak * (500000 - elapsed) / 500000;
        logo = (cube_rgb_t){value, value, value};
        hsv = false;
      }
    }
    if (hsv)
      led_strip_set_pixel_hsv(s_rgb_strip, 0, logo.r, logo.g, logo.b);
    else
      led_strip_set_pixel(s_rgb_strip, 0, logo.r, logo.g, logo.b);
    for (unsigned i = 0; i < 4; ++i)
      led_strip_set_pixel(s_rgb_strip, i + 1, enabled ? colors[i].r : 0,
                          enabled ? colors[i].g : 0, enabled ? colors[i].b : 0);
    if (__atomic_load_n(&s_authorization_fault, __ATOMIC_ACQUIRE)) {
      uint8_t red = now % 1000000 < 500000 ? 26 : 0;
      for (unsigned i = 0; i < 5; ++i)
        if (i != 2)
          led_strip_set_pixel(s_rgb_strip, i, red, 0, 0);
      hsv = false;
      logo = (cube_rgb_t){red, 0, 0};
    }
    if (recovery != LED_RECOVERY_OFF) {
      /* Deliberate raw PWM: physical recovery remains visible even at 0%,
       * during power-save/night mode or with all lights disabled. */
      bool on = recovery != LED_RECOVERY_WARNING ||
                ((now - recovery_started) % 1000000) < 500000;
      for (unsigned i = 0; i < 5; ++i)
        led_strip_set_pixel(s_rgb_strip, i, on ? 255 : 0,
                            recovery == LED_RECOVERY_ERASING ? 255 : 0, 0);
      hsv = false;
      logo = (cube_rgb_t){on ? 255 : 0,
                          recovery == LED_RECOVERY_ERASING ? 255 : 0, 0};
    }
    esp_err_t err = led_strip_refresh(s_rgb_strip);
    if (err != ESP_OK)
      ESP_LOGW(TAG, "Cube RGB refresh failed: %s", esp_err_to_name(err));
    else {
      s_visible_logo_lit = hsv ? logo.b != 0 : (logo.r || logo.g || logo.b);
      portENTER_CRITICAL(&s_logo_mux);
      if (s_recovery_mode == recovery)
        s_recovery_visible = recovery;
      portEXIT_CRITICAL(&s_logo_mux);
    }
    xSemaphoreGive(s_rgb_lock);
  }
}

static void cube_rgb_tick(void *unused) {
  (void)unused;
  xTaskNotifyGive(s_rgb_task);
}

static void cube_indicator_task(void *unused) {
  (void)unused;
  cube_indicator_state_t state = {0};
  int64_t next_snapshot = 0;
  for (;;) {
    /* Coalesce missed ticks instead of sending a burst to catch up. */
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    int64_t now = esp_timer_get_time();
    if (now >= next_snapshot) {
      cube_indicators_snapshot(&state);
      next_snapshot = now + 1000000;
    }
    cube_rgb_refresh(&state);
  }
}
static bool rgb_lock(void) {
  return s_rgb_lock && xSemaphoreTake(s_rgb_lock, 0) == pdTRUE;
}
static void rgb_unlock(void) {
  xSemaphoreGive(s_rgb_lock);
}
#else
static bool rgb_lock(void) {
  return true;
}
static void rgb_unlock(void) {
}
#endif

static void rgb_led_init(void) {
  led_strip_config_t strip_cfg = {
      .strip_gpio_num = CONFIG_LED_RGB_GPIO,
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
      .max_leds = 5,
#else
      .max_leds = 1,
#endif
      .led_model = LED_MODEL_WS2812,
      .flags.invert_out = false,
  };
  led_strip_rmt_config_t rmt_cfg = {
      .clk_src = RMT_CLK_SRC_DEFAULT,
      .resolution_hz = 10 * 1000 * 1000,
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
      /* 120 RGB bits + reset/end fit in one DMA half-buffer (128 symbols). */
      .mem_block_symbols = 256,
      .flags.with_dma = true,
#else
      .flags.with_dma = false,
#endif
  };

  if (led_strip_new_rmt_device(&strip_cfg, &rmt_cfg, &s_rgb_strip) != ESP_OK) {
    ESP_LOGE(TAG, "RGB LED init failed");
    s_rgb_strip = NULL;
    return;
  }

  led_strip_clear(s_rgb_strip);
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  s_rgb_lock = xSemaphoreCreateMutex();
  if (!s_rgb_lock || xTaskCreate(cube_indicator_task, "cube_led", 4096, NULL, 2,
                                 &s_rgb_task) != pdPASS) {
    ESP_LOGE(TAG, "Cube indicator task could not start");
    return;
  }
  const esp_timer_create_args_t timer_config = {
      .callback = cube_rgb_tick,
      .name = "cube_rgb",
      .skip_unhandled_events = true,
  };
  esp_err_t err = esp_timer_create(&timer_config, &s_rgb_timer);
  if (err == ESP_OK)
    err = esp_timer_start_periodic(s_rgb_timer, 1000000 / 30);
  if (err != ESP_OK)
    ESP_LOGE(TAG, "Cube RGB timer could not start: %s", esp_err_to_name(err));
#endif
  ESP_LOGI(TAG, "RGB LED initialized on GPIO %d", CONFIG_LED_RGB_GPIO);
}

static void rgb_led_set_color(uint8_t r, uint8_t g, uint8_t b) {
  if (!s_rgb_strip || !rgb_lock()) {
    return;
  }
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  s_cube_logo = (cube_rgb_t){r, g, b};
  s_cube_logo_hsv = false;
#endif
  led_strip_set_pixel(s_rgb_strip, 0, r, g, b);
#ifndef CONFIG_PRODUCT_ANYPLAY_CUBE
  led_strip_refresh(s_rgb_strip);
#endif
  rgb_unlock();
}

static void rgb_led_clear(void) {
  if (!s_rgb_strip || !rgb_lock()) {
    return;
  }
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  s_cube_logo = (cube_rgb_t){0};
  s_cube_logo_hsv = false;
#endif
  led_strip_set_pixel(s_rgb_strip, 0, 0, 0, 0);
#ifndef CONFIG_PRODUCT_ANYPLAY_CUBE
  led_strip_refresh(s_rgb_strip);
#endif
  rgb_unlock();
}

static void rgb_led_set_mode(led_mode_t mode) {
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  if (mode != s_rgb_mode) {
    portENTER_CRITICAL(&s_logo_mux);
    logo_delay_clear(&s_logo_delay);
    portEXIT_CRITICAL(&s_logo_mux);
  }
#endif
  s_rgb_mode = mode;

  switch (mode) {
  case LED_OFF:
    rgb_led_clear();
    break;
  case LED_STEADY: {
    // Color depends on current state - handled by on_playback_event
    break;
  }
  case LED_VU:
    // Handled by led_audio_feed
    break;
  default:
    break;
  }
}

static void rgb_led_set_vu(float norm, float bass_ratio) {
  if (s_rgb_mode != LED_VU || !s_rgb_strip) {
    return;
  }

  if (norm <= 0.0f || s_brightness == 0) {
    rgb_led_clear();
    return;
  }

  // Music dynamics modulate brightness within the configured indicator limit.
  // Cube feeds PCM before playback volume, so volume percentage adds no scale.
  uint8_t val = (uint8_t)(norm * (float)s_brightness);
  if (val < 1) {
    val = 1;
  }

  // Map to HSV hue: 170 (blue, quiet) -> 85 (green, medium) -> 0 (red, loud)
  uint16_t hue = (uint16_t)(170.0f * (1.0f - norm));

  // Shift towards purple/magenta when bassy
  if (bass_ratio > 0.3f) {
    hue = (uint16_t)(hue + (uint16_t)(bass_ratio * 60.0f));
    if (hue > 255) {
      hue = 255;
    }
  }

  // High saturation, reduce slightly at very high energy for warm white
  uint8_t sat = 255;
  if (norm > 0.85f) {
    sat = (uint8_t)(255 - (uint8_t)((norm - 0.85f) / 0.15f * 80.0f));
  }

  if (rgb_lock()) {
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
    s_cube_logo = (cube_rgb_t){hue, sat, val};
    s_cube_logo_hsv = true;
#endif
    led_strip_set_pixel_hsv(s_rgb_strip, 0, hue, sat, val);
#ifndef CONFIG_PRODUCT_ANYPLAY_CUBE
    led_strip_refresh(s_rgb_strip);
#endif
    rgb_unlock();
  }
}

#else
static void rgb_led_init(void) {
}
static void rgb_led_set_mode(led_mode_t mode) {
  (void)mode;
}
static void rgb_led_set_color(uint8_t r, uint8_t g, uint8_t b) {
  (void)r;
  (void)g;
  (void)b;
}
static void rgb_led_clear(void) {
}
static void rgb_led_set_vu(float norm, float bass_ratio) {
  (void)norm;
  (void)bass_ratio;
}
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
void led_recovery_set(led_recovery_t mode) {
  (void)mode;
}
bool led_recovery_visible(led_recovery_t mode) {
  (void)mode;
  return false;
}
#endif
#endif

// ============================================================================
// RTSP Event Handler
// ============================================================================

typedef enum {
  STATE_STANDBY,
  STATE_PAUSED,
  STATE_PLAYING,
  STATE_ERROR,
} led_state_t;

static led_state_t s_prev_state = STATE_STANDBY;
static led_state_t s_current_state = STATE_STANDBY;

static uint8_t scale_bright(uint8_t v) {
  return (uint8_t)((uint16_t)v * s_brightness / 255);
}

static void render_state(led_state_t state) {
  switch (state) {
  case STATE_PLAYING:
    status_led_set_mode(get_status_mode_playing());
    rgb_led_set_mode(get_rgb_mode_playing());
    error_led_set(false);
    break;

  case STATE_PAUSED:
    status_led_set_mode(get_status_mode_paused());
    rgb_led_set_mode(get_rgb_mode_paused());
    if (get_rgb_mode_paused() == LED_STEADY) {
#ifdef CONFIG_LED_RGB_COLOR_PAUSED
      uint32_t c = CONFIG_LED_RGB_COLOR_PAUSED;
      rgb_led_set_color(scale_bright((c >> 16) & 0xFF),
                        scale_bright((c >> 8) & 0xFF), scale_bright(c & 0xFF));
#else
      rgb_led_set_color(0, 0, scale_bright(0x33));
#endif
    }
    error_led_set(false);
    break;

  case STATE_STANDBY:
    status_led_set_mode(get_status_mode_standby());
    rgb_led_set_mode(get_rgb_mode_standby());
    if (get_rgb_mode_standby() == LED_STEADY) {
#ifdef CONFIG_LED_RGB_COLOR_STANDBY
      uint32_t c = CONFIG_LED_RGB_COLOR_STANDBY;
      rgb_led_set_color(scale_bright((c >> 16) & 0xFF),
                        scale_bright((c >> 8) & 0xFF), scale_bright(c & 0xFF));
#else
      rgb_led_set_color(0, scale_bright(0x11), 0);
#endif
    }
    error_led_set(false);
    break;

  case STATE_ERROR:
    rgb_led_set_mode(LED_STEADY);
#if CONFIG_LED_ERROR_GPIO >= 0
    // Dedicated error LED - turn off status to avoid mixed signals
    status_led_set_mode(LED_OFF);
#else
    // No error LED - use status LED to indicate error
    status_led_set_mode(LED_BLINK_FAST);
#endif
    rgb_led_set_color(scale_bright(0x80), 0, 0);
    error_led_set(true);
    break;
  }
}

static void apply_state(led_state_t state) {
  s_prev_state = s_current_state;
  s_current_state = state;

  ESP_LOGI(TAG, "LED state change: %d -> %d", s_prev_state, state);
  if (s_led_power_save) {
    return; // keep LEDs off until power-save clears
  }
  render_state(state);
}

static void on_playback_event(playback_source_t source, playback_event_t event,
                              const playback_event_data_t *data,
                              void *user_data) {
  (void)source;
  (void)data;
  (void)user_data;
  ESP_LOGD(TAG, "Playback event: %d", event);
  switch (event) {
  case PLAYBACK_EVENT_CONNECTED:
    apply_state(STATE_PAUSED);
    break;
  case PLAYBACK_EVENT_PLAYING:
    apply_state(STATE_PLAYING);
    break;
  case PLAYBACK_EVENT_PAUSED:
    apply_state(STATE_PAUSED);
    break;
  case PLAYBACK_EVENT_DISCONNECTED:
    apply_state(STATE_STANDBY);
    break;
  case PLAYBACK_EVENT_METADATA:
    break;
  case PLAYBACK_EVENT_VOLUME:
    break;
  }
}

// ============================================================================
// Audio VU Processing
// ============================================================================

#define SILENCE_THRESH     200
#define UPDATE_INTERVAL_US (1000000 / 30) // ~30 Hz

static int64_t s_last_update_us = 0;

// Sample @p i on the int16 scale, from whichever of the two buffers is set.
static inline int32_t level_at(const int16_t *pcm16, const int32_t *pcm32,
                               size_t i) {
  return pcm16 != NULL ? pcm16[i] : pcm32[i] >> 16;
}

static void audio_feed(const int16_t *pcm16, const int32_t *pcm32,
                       size_t stereo_samples) {
  if (stereo_samples == 0 || s_current_state != STATE_PLAYING) {
    return;
  }

  // Rate limit to ~30 Hz
  int64_t now = esp_timer_get_time();
  if (now - s_last_update_us < UPDATE_INTERVAL_US) {
    return;
  }
  s_last_update_us = now;

  size_t total = stereo_samples * 2;

  // Compute RMS energy
  uint64_t sum_sq = 0;
  for (size_t i = 0; i < total; i++) {
    int32_t s = level_at(pcm16, pcm32, i);
    sum_sq += (uint64_t)(s * s);
  }
  float rms = sqrtf((float)sum_sq / (float)total);

  // Simple bass energy estimate
  uint64_t diff_sum = 0;
  for (size_t i = 2; i < total; i += 2) {
    int32_t d = level_at(pcm16, pcm32, i) - level_at(pcm16, pcm32, i - 2);
    diff_sum += (uint64_t)(d < 0 ? -d : d);
  }
  float high_energy = (float)diff_sum / ((float)total / 2.0f);

  float bass_ratio = 0.0f;
  if (rms > SILENCE_THRESH) {
    bass_ratio = 1.0f - (high_energy / (rms * 2.0f + 1.0f));
    if (bass_ratio < 0.0f) {
      bass_ratio = 0.0f;
    }
    if (bass_ratio > 1.0f) {
      bass_ratio = 1.0f;
    }
  }

  float norm = 0.0f;
  if (rms >= SILENCE_THRESH) {
    norm = (rms - SILENCE_THRESH) / (16000.0f - SILENCE_THRESH);
    if (norm > 1.0f) {
      norm = 1.0f;
    }
  }

  status_led_set_vu(norm);
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE) && CONFIG_LED_RGB_GPIO >= 0
  portENTER_CRITICAL(&s_logo_mux);
  logo_delay_configure(&s_logo_delay, settings_get_audio_sync_offset_ms());
  bool delayed = s_logo_delay.delay_ms > 0;
  if (delayed)
    logo_delay_push(&s_logo_delay, now, norm, bass_ratio);
  portEXIT_CRITICAL(&s_logo_mux);
  if (!delayed)
    rgb_led_set_vu(norm, bass_ratio);
#else
  rgb_led_set_vu(norm, bass_ratio);
#endif
}

void led_audio_feed(const int16_t *pcm, size_t stereo_samples) {
  audio_feed(pcm, NULL, stereo_samples);
}

void led_audio_feed_q31(const int32_t *pcm, size_t stereo_samples) {
  audio_feed(NULL, pcm, stereo_samples);
}

// ============================================================================
// Public API
// ============================================================================

#if defined(CONFIG_RGB_SEL_GPIO) && CONFIG_RGB_SEL_GPIO >= 0
/** Mux RGB ownership: 0 = BP1048, 1 = ESP32. Boot default is BP1048. */
static void rgb_sel_init(void) {
  gpio_config_t io = {
      .pin_bit_mask = (1ULL << CONFIG_RGB_SEL_GPIO),
      .mode = GPIO_MODE_OUTPUT,
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_DISABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  if (gpio_config(&io) != ESP_OK) {
    ESP_LOGE(TAG, "RGB_SEL GPIO %d config failed", CONFIG_RGB_SEL_GPIO);
    return;
  }
  gpio_set_level(CONFIG_RGB_SEL_GPIO, 0);
  ESP_LOGI(TAG, "RGB_SEL GPIO %d = low (BP1048 owns RGB)", CONFIG_RGB_SEL_GPIO);
}
#endif

void led_init(void) {
  ESP_LOGI(TAG, "Initializing LED subsystem");
  ESP_LOGI(TAG, "  Status LED GPIO: %d", CONFIG_LED_STATUS_GPIO);
  ESP_LOGI(TAG, "  Error LED GPIO: %d", CONFIG_LED_ERROR_GPIO);
  ESP_LOGI(TAG, "  RGB LED GPIO: %d", CONFIG_LED_RGB_GPIO);
  ESP_LOGI(TAG, "  LED brightness: %d", CONFIG_LED_STATUS_BRIGHTNESS);

#if defined(CONFIG_RGB_SEL_GPIO) && CONFIG_RGB_SEL_GPIO >= 0
  // Settle the mux before touching the WS2812 line (default: BP1048 owns RGB).
  rgb_sel_init();
#endif

  uint8_t saved;
  if (settings_get_led_brightness(&saved) == ESP_OK) {
    s_user_brightness = saved;
  }
#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
  if (settings_get_indicator_brightness(&saved) == ESP_OK)
    s_indicator_brightness = saved;
#endif
  uint8_t limit = (uint16_t)s_runtime_limit * 255 / 100;
  s_brightness = s_user_brightness < limit ? s_user_brightness : limit;

  status_led_init();
  error_led_init();
  rgb_led_init();

  playback_events_register(on_playback_event, NULL);

  // Start in standby
  ESP_LOGI(TAG, "Starting in STANDBY state");
  apply_state(STATE_STANDBY);
  s_initialized = true;

  ESP_LOGI(TAG, "LED subsystem initialized");
}

void led_set_error(bool error) {
  if (error) {
    if (s_current_state != STATE_ERROR) {
      apply_state(STATE_ERROR);
    } else {
      render_state(STATE_ERROR);
    }
  } else if (s_current_state == STATE_ERROR) {
    apply_state(s_prev_state);
  }
}

void led_set_power_save(bool enable) {
  if (enable == s_led_power_save) {
    return;
  }
  s_led_power_save = enable;
  if (enable) {
    status_led_set_mode(LED_OFF);
    rgb_led_set_mode(LED_OFF);
    error_led_set(false);
  } else {
    render_state(s_current_state);
  }
}

esp_err_t led_set_brightness(uint8_t brightness) {
  esp_err_t err = settings_set_led_brightness(brightness);
  if (err != ESP_OK) {
    return err;
  }

  s_user_brightness = brightness;
  uint8_t limit = (uint16_t)s_runtime_limit * 255 / 100;
  s_brightness = brightness < limit ? brightness : limit;
#if CONFIG_LED_STATUS_GPIO >= 0
  s_status_duty = s_brightness;
  if (s_status_mode == LED_STEADY ||
      (s_status_mode >= LED_BLINK_SLOW && s_status_on)) {
    status_led_set_duty(s_status_duty);
  }
#endif
  // Re-render without changing previous/current state history.
  if (!s_led_power_save)
    render_state(s_current_state);
  return ESP_OK;
}

uint8_t led_get_brightness(void) {
  return s_user_brightness;
}

#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
esp_err_t led_set_indicator_brightness(uint8_t brightness) {
  esp_err_t err = settings_set_indicator_brightness(brightness);
  if (err == ESP_OK)
    s_indicator_brightness = brightness;
  return err;
}

uint8_t led_get_indicator_brightness(void) {
  return s_indicator_brightness;
}
void led_toggle_lights(void) {
  __atomic_fetch_xor(&s_user_lights_enabled, 1U, __ATOMIC_ACQ_REL);
#if CONFIG_LED_RGB_GPIO >= 0
  portENTER_CRITICAL(&s_logo_mux);
  s_feedback_pending = false;
  s_feedback_cancel = true;
  portEXIT_CRITICAL(&s_logo_mux);
#endif
}
bool led_lights_enabled(void) {
  return __atomic_load_n(&s_user_lights_enabled, __ATOMIC_ACQUIRE);
}
void led_button_feedback(void) {
#if CONFIG_LED_RGB_GPIO >= 0
  portENTER_CRITICAL(&s_logo_mux);
  s_feedback_pending = true;
  portEXIT_CRITICAL(&s_logo_mux);
#endif
}
#endif

void led_set_runtime_limit_percent(uint8_t percent) {
  if (percent > 100)
    percent = 100;
  s_runtime_limit = percent;
  uint8_t maximum = (uint16_t)percent * 255 / 100;
  s_brightness = s_user_brightness < maximum ? s_user_brightness : maximum;
  if (!s_initialized)
    return;
#if defined(CONFIG_RGB_SEL_GPIO) && CONFIG_RGB_SEL_GPIO >= 0
  /* BP1048 drives the shared RGB line normally. During a reduced night cap,
   * route the LED to ESP32 so the cap (including off) covers local sources. */
  if (percent < 100)
    rgb_led_clear(); /* prepare a black frame before taking ownership */
  gpio_set_level(CONFIG_RGB_SEL_GPIO, percent < 100 ? 1 : 0);
  if (percent < 100)
    rgb_led_clear(); /* latch the bounded frame on the newly selected line */
#endif
#if CONFIG_LED_STATUS_GPIO >= 0
  s_status_duty = s_brightness;
  if (!s_led_power_save && (s_status_mode == LED_STEADY || s_status_on))
    status_led_set_duty(s_status_duty);
#endif
  if (s_led_power_save || !s_brightness) {
    status_led_set_mode(LED_OFF);
    rgb_led_set_mode(LED_OFF);
    error_led_set(false);
  } else {
    render_state(s_current_state);
  }
}
