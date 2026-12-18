#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "software_eq_host/math_compat.h"
#include "../main/audio/software_eq_dsp.c"

static uint32_t random_state = 12345;
static float random_unit(void) {
  random_state = random_state * 1664525U + 1013904223U;
  return (float)(random_state >> 8) / 16777216;
}

/* Exercise the actual sample loop as well as the filter designer. */
static void test_tone_response(void) {
  static const unsigned tones[] = {20, 100, 1000, 10000, 20000};
  software_eq_config_t config;
  software_eq_design_t design;
  software_eq_engine_t engine;
  software_eq_default(&config);
  config.preset = 0;
  for (unsigned i = 0; i < sizeof(tones) / sizeof(*tones); ++i) {
    unsigned rate = 44100;
    unsigned hz = tones[i];
    config.bands[0] = (software_eq_band_t){true, SOFTWARE_EQ_PEAK, hz, 1, -6};
    assert(software_eq_design(&config, rate, &design));
    software_eq_engine_init(&engine, &design);
    double in_power = 0, out_power = 0;
    for (unsigned frame = 0; frame < rate; ++frame) {
      int16_t input = (int16_t)(20000 * sin(2 * EQ_PI * hz * frame / rate));
      int16_t pcm[2] = {input, 0};
      software_eq_engine_process(&engine, pcm, 1);
      assert(pcm[1] == 0);
      if (frame >= rate / 2) {
        in_power += input * input;
        out_power += pcm[0] * pcm[0];
      }
    }
    double measured = 10 * log10(out_power / in_power);
    assert(fabs(measured - software_eq_response(&design, hz, true)) < .05);
  }
}

int main(void) {
  test_tone_response();
  software_eq_config_t config;
  software_eq_design_t design;
  software_eq_engine_t engine;
  software_eq_default(&config);
  assert(config.bands[0].enabled && config.bands[0].frequency_hz == 100);
  assert(software_eq_design(&config, 44100, &design) && design.flat);
  software_eq_engine_init(&engine, &design);
  int16_t pcm[1024], expected[1024];
  for (unsigned i = 0; i < 1024; ++i)
    pcm[i] = (int16_t)(random_unit() * 65536 - 32768);
  memcpy(expected, pcm, sizeof(pcm));
  software_eq_engine_process(&engine, pcm, 512);
  assert(!memcmp(expected, pcm, sizeof(pcm)));
  config.preset = 0;
  config.bands[0] = (software_eq_band_t){true, SOFTWARE_EQ_PEAK, 1000, 1, 6};
  assert(software_eq_design(&config, 48000, &design));
  assert(fabs(software_eq_response(&design, 1000, false) - 6) < .005);
  assert(design.headroom_db < -5.99 && design.headroom_db > -6.01);
  software_eq_engine_init(&engine, &design);
  memset(pcm, 0, sizeof(pcm));
  pcm[0] = 32000;
  software_eq_engine_process(&engine, pcm, 512);
  for (unsigned i = 1; i < 1024; i += 2)
    assert(pcm[i] == 0);
  for (unsigned type = SOFTWARE_EQ_HIGH_PASS; type <= SOFTWARE_EQ_LOW_PASS;
       ++type) {
    config.bands[0] = (software_eq_band_t){true, type, 1000, 10, 0};
    assert(software_eq_design(&config, 44100, &design));
    assert(design.headroom_db < -19.9);
    for (unsigned point = 0; point < 3000; ++point) {
      double hz = 10 * pow(2205, point / 2999.0);
      assert(software_eq_response(&design, hz, true) < .002);
    }
  }
  /* Float-quantized exact peak bound must cover narrow Q peaks, endpoint
   * frequencies and shelves, not just the filter's user gain setting. */
  for (unsigned trial = 0; trial < 250; ++trial) {
    uint32_t rate = trial & 1 ? 44100 : 48000;
    config.bands[0] = (software_eq_band_t){
        true, trial % 5, 20 * powf(1000, random_unit()),
        .1f + 9.9f * random_unit(),
        trial % 5 >= 3 ? 0 : -12 + .5f * (unsigned)(49 * random_unit())};
    assert(software_eq_design(&config, rate, &design));
    for (unsigned point = 0; point < 3000; ++point) {
      double hz = rate * .5 * point / 2999;
      double response = software_eq_response(&design, hz, true);
      if (response > .03) {
        printf("peak bound failure type=%u hz=%f q=%f g=%f response=%f "
               "headroom=%f\n",
               config.bands[0].type, config.bands[0].frequency_hz,
               config.bands[0].q, config.bands[0].gain_db, response,
               design.headroom_db);
      }
      assert(response < .03);
    }
  }
  software_eq_default(&config);
  config.preset = 0;
  for (unsigned i = 0; i < SOFTWARE_EQ_BANDS; ++i)
    config.bands[i] = (software_eq_band_t){
        true, i % 5, 20 * powf(1000, i / 14.0f), 10, i % 5 >= 3 ? 0 : 12};
  assert(software_eq_design(&config, 48000, &design));
  software_eq_engine_init(&engine, &design);
  for (unsigned block = 0; block < 100; ++block) {
    for (unsigned i = 0; i < 1024; ++i)
      pcm[i] = random_unit() > .5 ? 32767 : -32768;
    software_eq_engine_process(&engine, pcm, 512);
  }
  assert(!engine.invalid_samples);
  software_eq_default(&config);
  assert(software_eq_design(&config, 48000, &design));
  software_eq_engine_update(&engine, &design);
  assert(engine.fade_frames == 480);
  software_eq_engine_process(&engine, pcm, 512);
  assert(!engine.fade_frames && engine.current.design.flat);
  memcpy(expected, pcm, sizeof(pcm));
  software_eq_engine_process(&engine, pcm, 512);
  assert(!memcmp(expected, pcm, sizeof(pcm)));
  config.preset = 0;
  config.bands[0].q = NAN;
  assert(!software_eq_validate(&config));
  config.bands[0].q = 10.1f;
  assert(!software_eq_validate(&config));
  config.bands[0].q = 1;
  config.bands[0].frequency_hz = 20001;
  assert(!software_eq_validate(&config));
  for (unsigned i = 1; i < SOFTWARE_EQ_PRESETS; ++i) {
    assert(software_eq_preset(i, &config));
    assert(software_eq_design(&config, 44100, &design));
    assert(software_eq_design(&config, 48000, &design));
  }
  puts("Software EQ DSP passed: transparent flat, real transfer functions, "
       "narrow resonance headroom, stereo isolation, 15-band stability and "
       "transition.");
  return 0;
}
