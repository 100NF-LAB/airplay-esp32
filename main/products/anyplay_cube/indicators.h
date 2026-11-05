#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
  CUBE_LINK_OFF,
  CUBE_LINK_SEARCHING,
  CUBE_LINK_CONNECTING,
  CUBE_LINK_CONNECTED,
} cube_link_state_t;

typedef struct {
  cube_link_state_t bt, wifi;
  bool bt_quality_valid, wifi_quality_valid, mic_active, boot_complete;
  int bt_rssi_delta, wifi_rssi;
} cube_indicator_state_t;

typedef struct {
  uint8_t r, g, b;
} cube_rgb_t;

/* Pixels 1..4 are BT/WIFI/MIC/POWER. Pixel 0 belongs to the audio logo. */
void cube_indicator_colors(const cube_indicator_state_t *state, uint64_t ms,
                           uint8_t maximum, cube_rgb_t colors[4]);
void cube_indicators_set_boot_complete(void);
void cube_indicators_set_mic_active(bool active);
void cube_indicators_snapshot(cube_indicator_state_t *state);
