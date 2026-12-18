#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

#define SOFTWARE_EQ_BANDS   15
#define SOFTWARE_EQ_PRESETS 6

typedef enum {
  SOFTWARE_EQ_PEAK,
  SOFTWARE_EQ_LOW_SHELF,
  SOFTWARE_EQ_HIGH_SHELF,
  SOFTWARE_EQ_HIGH_PASS,
  SOFTWARE_EQ_LOW_PASS
} software_eq_type_t;

typedef struct {
  bool enabled;
  uint8_t type;
  float frequency_hz;
  float q;
  float gain_db;
} software_eq_band_t;

typedef struct {
  uint8_t preset; /* custom, original, bass, treble, vocal, soft */
  bool advanced;
  software_eq_band_t bands[SOFTWARE_EQ_BANDS];
} software_eq_config_t;

typedef struct {
  float b0, b1, b2, a1, a2;
} software_eq_coeff_t;

#ifdef CONFIG_IDF_TARGET_ESP32C5
typedef struct {
  int32_t b0, b1, b2, a1, a2;
} software_eq_fixed_coeff_t;
#endif

typedef struct {
  software_eq_coeff_t coefficients[SOFTWARE_EQ_BANDS];
#ifdef CONFIG_IDF_TARGET_ESP32C5
  // Q27 numerators include their section's share of the headroom.
  software_eq_fixed_coeff_t fixed[SOFTWARE_EQ_BANDS];
#endif
  uint16_t enabled_mask;
  uint32_t sample_rate;
  float headroom_db;
  float scale;
  bool flat;
} software_eq_design_t;

typedef struct {
  software_eq_design_t design;
#ifdef CONFIG_IDF_TARGET_ESP32C5
  int64_t state[SOFTWARE_EQ_BANDS][2][2];
#else
  float state[SOFTWARE_EQ_BANDS][2][2];
#endif
} software_eq_chain_t;

typedef struct {
  software_eq_chain_t current, next;
  uint32_t fade_position, fade_frames;
#ifdef CONFIG_IDF_TARGET_ESP32C5
  int32_t protection_gain;
#else
  float protection_gain;
#endif
  uint32_t limited_frames, invalid_samples;
} software_eq_engine_t;

void software_eq_default(software_eq_config_t *config);
bool software_eq_preset(unsigned preset, software_eq_config_t *config);
bool software_eq_validate(const software_eq_config_t *config);
bool software_eq_design(const software_eq_config_t *config,
                        uint32_t sample_rate, software_eq_design_t *design);
double software_eq_response(const software_eq_design_t *design,
                            double frequency, bool with_headroom);
void software_eq_engine_init(software_eq_engine_t *engine,
                             const software_eq_design_t *design);
void software_eq_engine_update(software_eq_engine_t *engine,
                               const software_eq_design_t *design);
void software_eq_engine_reset(software_eq_engine_t *engine);
void software_eq_engine_process(software_eq_engine_t *engine, int16_t *pcm,
                                size_t frames);
