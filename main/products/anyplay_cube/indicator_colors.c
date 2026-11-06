#include "indicators.h"
#include <math.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#else
/* Portable host tests use the same defaults as Kconfig. */
#define CONFIG_CUBE_INDICATOR_WEIGHT_R 3125
#define CONFIG_CUBE_INDICATOR_WEIGHT_G 5391
#define CONFIG_CUBE_INDICATOR_WEIGHT_B 1484
#define CONFIG_CUBE_INDICATOR_GAMMA    100
#endif

static uint8_t pwm_byte(float value) {
  if (!(value > 0.f)) /* Also reject NaN before converting to an integer. */
    return 0;
  if (value >= 255.f)
    return 255;
  return (uint8_t)(value + .5f);
}

static float intensity_curve(uint8_t maximum, unsigned gamma_percent) {
  if (!maximum || maximum == 255 || gamma_percent == 100)
    return maximum;
  /* One scalar curve, not three channel curves: preserve chromatic ratios.
   * Default 1.0 bypasses powf; other build calibrations cost one powf/frame. */
  return 255.f * powf(maximum / 255.f, gamma_percent / 100.f);
}

static cube_rgb_t weighted_color(uint8_t r, uint8_t g, uint8_t b, float maximum,
                                 const uint16_t weights[3]) {
  unsigned peak = r > g ? r : g;
  if (b > peak)
    peak = b;
  float light =
      (float)r * weights[0] + (float)g * weights[1] + (float)b * weights[2];
  if (!peak || !(maximum > 0.f) || !(light > 0.f) || !weights[1])
    return (cube_rgb_t){0};
  if (maximum > 255.f)
    maximum = 255.f;
  /* Green at the input peak is the reference, preserving dim input colours.
   * Never boost weaker primaries or mixtures. This replaces sum balancing;
   * all channels share one gain, with quantization only at the final PWM. */
  float reference = (float)peak * weights[1];
  float gain = light > reference ? reference / light : 1.f;
  float scale = gain * (maximum / 255.f);
  return (cube_rgb_t){pwm_byte(r * scale), pwm_byte(g * scale),
                      pwm_byte(b * scale)};
}

static cube_rgb_t color(uint8_t r, uint8_t g, uint8_t b, float maximum) {
  static const uint16_t weights[] = {CONFIG_CUBE_INDICATOR_WEIGHT_R,
                                     CONFIG_CUBE_INDICATOR_WEIGHT_G,
                                     CONFIG_CUBE_INDICATOR_WEIGHT_B};
  return weighted_color(r, g, b, maximum, weights);
}

static float breathe(uint64_t ms, unsigned period, float maximum) {
  float phase = (float)(ms % period) / period;
  return (0.5f - 0.5f * cosf(phase * 6.28318530718f)) * maximum;
}

static cube_rgb_t link_color(cube_link_state_t state, bool valid, int quality,
                             int good, int fair, uint64_t ms, float maximum) {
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
                           uint8_t level, cube_rgb_t colors[4]) {
  float maximum = intensity_curve(level, CONFIG_CUBE_INDICATOR_GAMMA);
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
