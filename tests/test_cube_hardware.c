#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "software_eq_host/math_compat.h"
#ifdef __TINYC__
#define cosf(value)  ((float)cos((double)(value)))
#define sinf(value)  ((float)sin((double)(value)))
#define sqrtf(value) ((float)sqrt((double)(value)))
#endif
#include "../main/products/anyplay_cube/indicator_colors.c"
#include "../main/products/anyplay_cube/calibration_math.c"

int main(void) {
  cube_indicator_state_t state = {0};
  cube_rgb_t colors[4];
  cube_indicator_colors(&state, 1000, 255, colors);
  assert(colors[3].r == 255 && !colors[3].g && !colors[3].b);
  assert(colors[2].r == 255 && colors[2].g == 255 && colors[2].b == 255);
  state.bt = CUBE_LINK_SEARCHING;
  state.wifi = CUBE_LINK_CONNECTING;
  state.mic_active = true;
  cube_indicator_colors(&state, 500, 100, colors);
  assert(colors[0].b >= 49 && colors[0].b <= 50);
  assert(colors[1].b == 100 && colors[2].g == 0);
  state.boot_complete = true;
  state.bt = state.wifi = CUBE_LINK_CONNECTED;
  state.bt_quality_valid = state.wifi_quality_valid = true;
  state.bt_rssi_delta = 0;
  state.wifi_rssi = -60;
  cube_indicator_colors(&state, 1000, 51, colors);
  assert(!colors[0].r && colors[0].g == 51);
  assert(!colors[1].r && colors[1].g == 51 && colors[3].b == 51);
  state.bt_rssi_delta = -10;
  state.wifi_rssi = -75;
  cube_indicator_colors(&state, 1000, 255, colors);
  assert(colors[0].r == 255 && colors[0].g == 255);
  assert(colors[1].r == 255 && colors[1].g == 255);
  state.bt_rssi_delta = -11;
  state.wifi_rssi = -76;
  cube_indicator_colors(&state, 1000, 255, colors);
  assert(colors[0].r == 255 && !colors[0].g);
  assert(colors[1].r == 255 && !colors[1].g);
  cube_indicator_colors(&state, 1000, 38, colors);
  assert(colors[3].r == 38 && colors[3].g == 38 && colors[3].b == 38);
  cube_indicator_colors(&state, 1000, 0, colors);
  for (unsigned i = 0; i < 4; ++i)
    assert(!colors[i].r && !colors[i].g && !colors[i].b);

  const size_t count = 19000, position = 5713;
  int16_t *pcm = calloc(count * 2, sizeof(int16_t));
  assert(pcm);
  float peak, confidence;
  assert(!cube_probe_find(pcm, count, 0, 16000, &peak, &confidence));
  /* Right slot, inverted polarity, DC offset, deterministic background noise.
   */
  unsigned noise = 123;
  for (unsigned i = 0; i < count; ++i) {
    noise = noise * 1664525u + 1013904223u;
    pcm[2 * i + 1] = 300 + ((noise >> 24) - 128);
  }
  for (unsigned i = 0; i < CUBE_PROBE_SAMPLES; ++i)
    pcm[2 * (position + i) + 1] -=
        (int16_t)(5000.f * cube_probe((float)i / CUBE_MIC_RATE, false));
  assert(cube_probe_find(pcm, count, 100, 16000, &peak, &confidence));
  assert(fabsf(peak - position) <= 1 && confidence > .9f);
  /* Competing equally strong echo must not produce an accepted calibration. */
  for (unsigned i = 0; i < CUBE_PROBE_SAMPLES; ++i)
    pcm[2 * (position + 2400 + i) + 1] +=
        (int16_t)(5000.f * cube_probe((float)i / CUBE_MIC_RATE, false));
  assert(!cube_probe_find(pcm, count, 100, 16000, &peak, &confidence));
  free(pcm);
  int32_t offset;
  float good[] = {243.4f, 245.6f, 244.5f}, unstable[] = {200, 250, 300};
  assert(cube_calibration_offset(good, &offset) && offset == -245);
  assert(!cube_calibration_offset(unstable, &offset));
  good[0] = NAN;
  assert(!cube_calibration_offset(good, &offset));
  puts("Cube indicator periods/quality/limits and acoustic correlation passed");
  return 0;
}
