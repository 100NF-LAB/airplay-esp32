// SPDX-FileCopyrightText: 2026 airplay-esp32 contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
void led_set_authorization_fault(bool enabled);

typedef enum {
  LED_OFF,
  LED_STEADY,
  LED_BLINK_SLOW,   // 100ms on, 2500ms off (standby)
  LED_BLINK_MEDIUM, // 500ms on/off (paused)
  LED_BLINK_FAST,   // 250ms on/off
  LED_VU,           // Audio visualization
} led_mode_t;

/**
 * Initialize LED subsystem and register for RTSP events.
 */
void led_init(void);

/**
 * Feed audio samples for VU meter mode.
 * Call this from the audio path when playing.
 */
void led_audio_feed(const int16_t *pcm, size_t stereo_samples);

/**
 * The same, for audio already in 32-bit I2S words (CONFIG_I2S_32BIT_OUTPUT).
 */
void led_audio_feed_q31(const int32_t *pcm, size_t stereo_samples);

/**
 * Set error state (e.g., speaker fault, decode failure).
 * Clears automatically on next playback state change.
 */
void led_set_error(bool error);

/**
 * Force all LEDs off while the BP1048 SoC is powered down.
 * Clearing restores the previous playback/standby LED mode.
 */
void led_set_power_save(bool enable);

/**
 * Set LED brightness (0–255). Persists to NVS and takes effect immediately.
 */
esp_err_t led_set_brightness(uint8_t brightness);

/**
 * Get current LED brightness (0–255).
 */
uint8_t led_get_brightness(void);

#ifdef CONFIG_PRODUCT_ANYPLAY_CUBE
/* On Cube the legacy brightness controls LOGO; status pixels are independent.
 */
esp_err_t led_set_indicator_brightness(uint8_t brightness);
uint8_t led_get_indicator_brightness(void);
/* Runtime switch for all five Cube pixels; does not change saved levels. */
void led_toggle_lights(void);
bool led_lights_enabled(void);
/* Queue a 500 ms LOGO gesture acknowledgement for the existing 30 Hz task. */
void led_button_feedback(void);
typedef enum {
  LED_RECOVERY_OFF,
  LED_RECOVERY_WARNING,
  LED_RECOVERY_ERASING,
  LED_RECOVERY_FAILED
} led_recovery_t;
/* Physical factory-reset overlay; overrides every saved/runtime light limit.
 * Only the existing 30 Hz sender transmits. visible confirms a successful
 * frame.
 */
void led_recovery_set(led_recovery_t mode);
bool led_recovery_visible(led_recovery_t mode);
#endif

/* Temporary cap; does not overwrite the user's persisted brightness. */
void led_set_runtime_limit_percent(uint8_t percent);
