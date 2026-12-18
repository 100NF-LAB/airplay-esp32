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

static void test_raw_pdm(void) {
  const size_t position = 701, count = 2560;
  int16_t *pcm = calloc(count * 2, sizeof(int16_t));
  assert(pcm);
  for (unsigned channel = 0; channel < 2; ++channel) {
    cube_pdm_filter_t filter = {0};
    unsigned accumulator = 0;
    for (size_t frame = 0; frame < count; frame += 80) {
      uint16_t raw[80 * 2 * CUBE_PDM_WORDS_PER_SAMPLE] = {0};
      for (unsigned i = 0; i < 80; ++i) {
        float t = ((int)(frame + i) - (int)position) / (float)CUBE_MIC_RATE;
        int sample = (int)(5000.f * cube_probe(t, false));
        // First-order sigma-delta modulator, with the unused slot stuck low.
        for (unsigned bit = 0; bit < 64; ++bit) {
          accumulator += (unsigned)(32768 + sample);
          if (accumulator >= 65536) {
            accumulator -= 65536;
            raw[(i * 4 + bit / 16) * 2 + channel] |= 1u << (bit % 16);
          }
        }
      }
      cube_pdm_to_pcm(&filter, raw, pcm + frame * 2, 80);
    }
    float peak, confidence;
    assert(cube_probe_find(pcm, count, 0, 1500, &peak, &confidence));
    assert(fabsf(peak - position) <= 1 && confidence > .95f);
    assert(pcm[2 * position + (1 - channel)] == INT16_MIN);
  }
  free(pcm);
}

static void test_color_balance(void) {
  const uint16_t weights[] = {3125, 5391, 1484};
  cube_rgb_t red = color(255, 0, 0, 255);
  cube_rgb_t yellow = color(255, 255, 0, 255);
  cube_rgb_t white = color(255, 255, 255, 255);
  assert(red.r == 255 && !red.g && !red.b);
  assert(yellow.r == 161 && yellow.g == 161 && !yellow.b);
  assert(white.r == 137 && white.g == 137 && white.b == 137);
  cube_rgb_t dim = color(30, 30, 30, 255);
  assert(dim.r == 16 && dim.g == 16 && dim.b == 16);
  cube_rgb_t magenta = color(255, 0, 255, 255);
  assert(magenta.r == 255 && !magenta.g && magenta.b == 255);
  const uint8_t samples[][3] = {{0, 0, 0},     {255, 0, 0},     {0, 255, 0},
                                {0, 0, 255},   {255, 255, 0},   {255, 0, 255},
                                {0, 255, 255}, {255, 255, 255}, {64, 128, 255},
                                {8, 16, 32},   {17, 17, 17},    {128, 64, 0},
                                {1, 2, 3},     {255, 254, 1},   {60, 0, 0},
                                {0, 60, 0},    {0, 0, 60}};
  for (unsigned n = 0; n < sizeof(samples) / sizeof(samples[0]); ++n) {
    unsigned peak = 0, previous[3] = {0};
    double light = 0;
    for (unsigned i = 0; i < 3; ++i) {
      if (samples[n][i] > peak)
        peak = samples[n][i];
      light += samples[n][i] * weights[i];
    }
    double reference = peak * weights[1];
    double gain = light > reference ? reference / light : 1.;
    for (unsigned level = 0; level <= 255; ++level) {
      cube_rgb_t out =
          color(samples[n][0], samples[n][1], samples[n][2], level);
      unsigned values[] = {out.r, out.g, out.b};
      double output_light = 0;
      for (unsigned i = 0; i < 3; ++i) {
        double expected = samples[n][i] * gain * level / 255.;
        /* One final rounding, with no out-of-range conversion or boost. */
        assert(fabs(values[i] - expected) <= .501);
        assert(values[i] >= previous[i] && values[i] <= samples[n][i]);
        previous[i] = values[i];
        output_light += values[i] * weights[i];
        for (unsigned j = 0; j < 3; ++j) {
          int difference = (int)(values[i] * samples[n][j]) -
                           (int)(values[j] * samples[n][i]);
          assert(abs(difference) <= (int)peak);
        }
      }
      double budget = (light < reference ? light : reference) * level / 255.;
      assert(fabs(output_light - budget) <= 5001.); /* Half an RGB LSB. */
    }
  }
  /* Sweep every RGB cube edge, including the limiter knee and white. A
   * single input-channel increment may change any output by at most 2 LSB. */
  for (unsigned varying = 0; varying < 3; ++varying) {
    for (unsigned edge = 0; edge < 4; ++edge) {
      uint8_t in[3] = {0};
      in[(varying + 1) % 3] = (edge & 1) ? 255 : 0;
      in[(varying + 2) % 3] = (edge & 2) ? 255 : 0;
      cube_rgb_t prev = color(in[0], in[1], in[2], 255);
      for (unsigned step = 1; step <= 255; ++step) {
        in[varying] = step;
        cube_rgb_t out = color(in[0], in[1], in[2], 255);
        assert(abs((int)out.r - prev.r) <= 2);
        assert(abs((int)out.g - prev.g) <= 2);
        assert(abs((int)out.b - prev.b) <= 2);
        prev = out;
      }
    }
  }
  const unsigned periods[] = {1000, 2000};
  for (unsigned n = 0; n < 2; ++n) {
    unsigned previous = 0;
    for (unsigned ms = 0; ms <= periods[n]; ms += 10) {
      float envelope = breathe(ms, periods[n], 255);
      cube_rgb_t out = color(255, 255, 255, envelope);
      assert(fabs(out.r - envelope * .5391) <= .501);
      assert(out.r == out.g && out.g == out.b);
      assert(ms <= periods[n] / 2 ? out.r >= previous : out.r <= previous);
      previous = out.r;
    }
    cube_rgb_t quarter =
        color(255, 255, 255, breathe(periods[n] / 4, periods[n], 255));
    cube_rgb_t crest =
        color(255, 255, 255, breathe(periods[n] / 2, periods[n], 255));
    assert(quarter.r == 69 && crest.r == 137);
  }
  /* Calibration ratios can change without adding colour-specific branches. */
  const uint16_t alternate[] = {1, 2, 1}, invalid[] = {0, 0, 0};
  cube_rgb_t alt = weighted_color(255, 255, 255, 255, alternate);
  assert(alt.r == 128 && alt.g == 128 && alt.b == 128);
  alt = weighted_color(255, 255, 255, 255, invalid);
  assert(!alt.r && !alt.g && !alt.b);
  alt = color(255, 255, 255, NAN);
  assert(!alt.r && !alt.g && !alt.b);
  alt = color(255, 255, 255, 999);
  assert(alt.r == 137);
  assert(pwm_byte(NAN) == 0 && pwm_byte(-1) == 0 && pwm_byte(INFINITY) == 255);
  for (unsigned gamma = 100; gamma <= 300; gamma += 50) {
    float previous = 0;
    for (unsigned level = 0; level <= 255; ++level) {
      float curved = intensity_curve(level, gamma);
      assert(curved >= previous && curved <= level + .0001f);
      if (gamma == 100)
        assert(curved == level); /* Default is an exact bypass. */
      cube_rgb_t out = color(255, 255, 255, curved);
      assert(fabs(out.r - 255. * .5391 * pow(level / 255., gamma / 100.)) <=
             .501);
      previous = curved;
    }
    assert(previous == 255);
  }
  /* No intermediate 8-bit rounding of Gamma or breathing at low levels. */
  assert(fabs(intensity_curve(128, 200) - 64.25098f) < .001f);
  cube_rgb_t faint = color(255, 255, 255, .94f);
  assert(faint.r == 1 && faint.g == 1 && faint.b == 1);
}

int main(void) {
  test_raw_pdm();
  test_color_balance();
  cube_indicator_state_t state = {0};
  cube_rgb_t colors[4];
  cube_indicator_colors(&state, 1000, 255, colors);
  assert(colors[3].r == 255 && !colors[3].g && !colors[3].b);
  assert(colors[2].r == 137 && colors[2].g == 137 && colors[2].b == 137);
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
  assert(!colors[1].r && colors[1].g == 51 && colors[3].b == 27);
  state.bt_rssi_delta = -10;
  state.wifi_rssi = -75;
  cube_indicator_colors(&state, 1000, 255, colors);
  assert(colors[0].r == 161 && colors[0].g == 161);
  assert(colors[1].r == 161 && colors[1].g == 161);
  state.bt_rssi_delta = -11;
  state.wifi_rssi = -76;
  cube_indicator_colors(&state, 1000, 255, colors);
  assert(colors[0].r == 255 && !colors[0].g);
  assert(colors[1].r == 255 && !colors[1].g);
  cube_indicator_colors(&state, 1000, 38, colors);
  assert(colors[3].r == 20 && colors[3].g == 20 && colors[3].b == 20);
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
  puts("Cube weighted light model, gradients, Gamma, breathing/limits and "
       "acoustic correlation passed");
  return 0;
}
