#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

/* Hooks are nonblocking except the two ordered boot initializers. */
esp_err_t product_runtime_init(void);
esp_err_t product_runtime_display_ready(void);
void product_volume_changed(float db);
void product_set_local_mute(bool muted);
void product_set_playing(bool playing);
void product_track_update(const char *title, bool has_progress,
                          uint32_t position_ms, uint32_t duration_ms);
/* NULL text fields are absent; an empty string explicitly clears a field. */
void product_media_update(const char *title, const char *artist,
                          const char *album, bool has_progress,
                          uint32_t position_ms, uint32_t duration_ms);
void product_track_reset(void);
void product_output_progress(uint32_t sample_rate, uint8_t slot_bits);
int32_t product_output_gain_q15(int32_t normal_q15);
int32_t product_output_ramp_q15(int32_t current, int32_t target);
void product_output_report_q15(int32_t q15);
