#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
typedef struct {
  bool enabled;
  uint16_t start_minute, end_minute;
  uint8_t volume_limit, led_limit;
} night_mode_config_t;
typedef struct {
  night_mode_config_t config;
  bool active, waiting_for_time;
  uint8_t effective_volume_limit, effective_led_limit;
} night_mode_status_t;
esp_err_t night_mode_init(void);
esp_err_t night_mode_get_status(night_mode_status_t *out);
esp_err_t night_mode_set_config(const night_mode_config_t *config);
void night_mode_user_volume_changed(void);
uint8_t night_mode_volume_limit_percent(void);
uint8_t night_mode_led_limit_percent(void);
int32_t night_mode_limit_q15(int32_t requested);
uint8_t night_mode_limit_steps(uint8_t requested, uint8_t maximum);
bool night_mode_in_window(unsigned minute, unsigned start, unsigned end);
/* Reevaluate immediately after time synchronization/configuration changes. */
void night_mode_refresh(void);
