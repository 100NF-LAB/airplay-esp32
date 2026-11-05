#include "indicators.h"
#include <math.h>

static cube_rgb_t color(uint8_t r, uint8_t g, uint8_t b, uint8_t maximum) {
  return (cube_rgb_t){(uint16_t)r * maximum / 255, (uint16_t)g * maximum / 255,
                      (uint16_t)b * maximum / 255};
}

static uint8_t breathe(uint64_t ms, unsigned period, uint8_t maximum) {
  float phase = (float)(ms % period) / period;
  return (uint8_t)((0.5f - 0.5f * cosf(phase * 6.28318530718f)) * maximum);
}

static cube_rgb_t link_color(cube_link_state_t state, bool valid, int quality,
                             int good, int fair, uint64_t ms, uint8_t maximum) {
  if (state == CUBE_LINK_SEARCHING || state == CUBE_LINK_CONNECTING)
    return color(
        0, 0, 255,
        breathe(ms, state == CUBE_LINK_SEARCHING ? 2000 : 1000, maximum));
  if (state != CUBE_LINK_CONNECTED)
    return (cube_rgb_t){0};
  if (!valid)
    return color(0, 0, 255, maximum);
  if (quality >= good)
    return color(0, 255, 0, maximum);
  if (quality >= fair)
    return color(255, 255, 0, maximum);
  return color(255, 0, 0, maximum);
}

void cube_indicator_colors(const cube_indicator_state_t *s, uint64_t ms,
                           uint8_t maximum, cube_rgb_t colors[4]) {
  /* Classic BT reports distance from the controller's golden RSSI range,
   * not absolute dBm: zero/positive is good, negative values are weaker. */
  colors[0] = link_color(s->bt, s->bt_quality_valid, s->bt_rssi_delta, 0, -10,
                         ms, maximum);
  colors[1] = link_color(s->wifi, s->wifi_quality_valid, s->wifi_rssi, -60, -75,
                         ms, maximum);
  colors[2] = s->mic_active ? color(255, 0, 0, breathe(ms, 2000, maximum))
                            : color(255, 255, 255, maximum);
  colors[3] = s->boot_complete ? color(255, 255, 255, maximum)
                               : color(255, 0, 0, breathe(ms, 2000, maximum));
}
