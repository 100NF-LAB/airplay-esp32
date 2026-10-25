#include "software_eq_dsp.h"

#include <math.h>
#include <string.h>

#define EQ_PI 3.14159265358979323846

void software_eq_default(software_eq_config_t *config) {
  memset(config, 0, sizeof(*config));
  config->preset = 1;
  for (unsigned i = 0; i < SOFTWARE_EQ_BANDS; ++i) {
    config->bands[i].frequency_hz = 100;
    config->bands[i].q = 1;
  }
  config->bands[0].enabled = true;
}

static void preset_band(software_eq_config_t *config, unsigned index,
                        software_eq_type_t type, float hz, float q,
                        float gain) {
  config->bands[index] = (software_eq_band_t){true, type, hz, q, gain};
}

bool software_eq_preset(unsigned preset, software_eq_config_t *config) {
  if (!preset || preset >= SOFTWARE_EQ_PRESETS)
    return false;
  software_eq_default(config);
  config->preset = (uint8_t)preset;
  switch (preset) {
  case 2:
    preset_band(config, 0, SOFTWARE_EQ_LOW_SHELF, 100, 0.70710678f, 4);
    break;
  case 3:
    preset_band(config, 0, SOFTWARE_EQ_HIGH_SHELF, 4000, 0.70710678f, 3);
    break;
  case 4:
    preset_band(config, 0, SOFTWARE_EQ_LOW_SHELF, 150, 0.70710678f, -2);
    preset_band(config, 1, SOFTWARE_EQ_PEAK, 2500, 0.8f, 3);
    break;
  case 5:
    preset_band(config, 0, SOFTWARE_EQ_LOW_SHELF, 150, 0.70710678f, 3);
    preset_band(config, 1, SOFTWARE_EQ_HIGH_SHELF, 6000, 0.70710678f, -2);
    break;
  default:
    break;
  }
  return true;
}

bool software_eq_validate(const software_eq_config_t *config) {
  if (!config || config->preset >= SOFTWARE_EQ_PRESETS)
    return false;
  for (unsigned i = 0; i < SOFTWARE_EQ_BANDS; ++i) {
    const software_eq_band_t *band = &config->bands[i];
    if (band->type > SOFTWARE_EQ_LOW_PASS || !isfinite(band->frequency_hz) ||
        band->frequency_hz < 20 || band->frequency_hz > 20000 ||
        !isfinite(band->q) || band->q < 0.1f || band->q > 10 ||
        !isfinite(band->gain_db) || band->gain_db < -12 || band->gain_db > 12 ||
        floor((double)band->gain_db * 2) != (double)band->gain_db * 2 ||
        (band->type >= SOFTWARE_EQ_HIGH_PASS && band->gain_db != 0))
      return false;
  }
  if (config->preset) {
    software_eq_config_t preset;
    software_eq_preset(config->preset, &preset);
    for (unsigned i = 0; i < SOFTWARE_EQ_BANDS; ++i) {
      const software_eq_band_t *a = &config->bands[i], *b = &preset.bands[i];
      if (a->enabled != b->enabled || a->type != b->type ||
          a->frequency_hz != b->frequency_hz || fabsf(a->q - b->q) > 0.00001f ||
          a->gain_db != b->gain_db)
        return false;
    }
  }
  return true;
}

static bool design_band(const software_eq_band_t *band, uint32_t rate,
                        software_eq_coeff_t *out) {
  double w = 2 * EQ_PI * band->frequency_hz / rate;
  double c = cos(w), alpha = sin(w) / (2 * band->q);
  double a = pow(10, band->gain_db / 40.0), beta = 2 * sqrt(a) * alpha;
  double b0, b1, b2, a0, a1, a2;
  switch (band->type) {
  case SOFTWARE_EQ_PEAK:
    b0 = 1 + alpha * a;
    b1 = -2 * c;
    b2 = 1 - alpha * a;
    a0 = 1 + alpha / a;
    a1 = -2 * c;
    a2 = 1 - alpha / a;
    break;
  case SOFTWARE_EQ_LOW_SHELF:
    b0 = a * ((a + 1) - (a - 1) * c + beta);
    b1 = 2 * a * ((a - 1) - (a + 1) * c);
    b2 = a * ((a + 1) - (a - 1) * c - beta);
    a0 = (a + 1) + (a - 1) * c + beta;
    a1 = -2 * ((a - 1) + (a + 1) * c);
    a2 = (a + 1) + (a - 1) * c - beta;
    break;
  case SOFTWARE_EQ_HIGH_SHELF:
    b0 = a * ((a + 1) + (a - 1) * c + beta);
    b1 = -2 * a * ((a - 1) + (a + 1) * c);
    b2 = a * ((a + 1) + (a - 1) * c - beta);
    a0 = (a + 1) - (a - 1) * c + beta;
    a1 = 2 * ((a - 1) - (a + 1) * c);
    a2 = (a + 1) - (a - 1) * c - beta;
    break;
  case SOFTWARE_EQ_HIGH_PASS:
    b0 = (1 + c) / 2;
    b1 = -(1 + c);
    b2 = b0;
    a0 = 1 + alpha;
    a1 = -2 * c;
    a2 = 1 - alpha;
    break;
  case SOFTWARE_EQ_LOW_PASS:
    b0 = (1 - c) / 2;
    b1 = 1 - c;
    b2 = b0;
    a0 = 1 + alpha;
    a1 = -2 * c;
    a2 = 1 - alpha;
    break;
  default:
    return false;
  }
  *out = (software_eq_coeff_t){(float)(b0 / a0), (float)(b1 / a0),
                               (float)(b2 / a0), (float)(a1 / a0),
                               (float)(a2 / a0)};
  /* Jury stability test AFTER float quantization. */
  return isfinite(out->b0) && isfinite(out->b1) && isfinite(out->b2) &&
         isfinite(out->a1) && isfinite(out->a2) && fabs(out->a2) < 1 &&
         1.0 + out->a1 + out->a2 > 0 && 1.0 - out->a1 + out->a2 > 0;
}

static double magnitude_squared(const software_eq_coeff_t *c, double cosine) {
  double sine = sqrt(fmax(0, 1 - cosine * cosine));
  double c2 = 2 * cosine * cosine - 1, s2 = 2 * sine * cosine;
  double nr = c->b0 + c->b1 * cosine + c->b2 * c2;
  double ni = c->b1 * sine + c->b2 * s2;
  double dr = 1 + c->a1 * cosine + c->a2 * c2;
  double di = c->a1 * sine + c->a2 * s2;
  return (nr * nr + ni * ni) / (dr * dr + di * di);
}

/* Each real biquad's |H|^2 is a quadratic ratio in sin(w/2)^2. Its extrema are
 * endpoints or roots of a quadratic derivative. This includes HP/LP resonance,
 * unlike summing positive gain controls or a sparse frequency grid. */
static double section_peak(const software_eq_coeff_t *c) {
  double b0 = c->b0, b1 = c->b1, b2 = c->b2, a1 = c->a1, a2 = c->a2;
  /* Form the DC constants as squares directly. Expanding in cos(w) first
   * subtracts nearly equal O(1) terms and loses narrow low-frequency peaks. */
  double n0 = (b0 + b1 + b2) * (b0 + b1 + b2);
  double n1 = -4 * (b1 * (b0 + b2) + 4 * b0 * b2), n2 = 16 * b0 * b2;
  double d0 = (1 + a1 + a2) * (1 + a1 + a2);
  double d1 = -4 * (a1 * (1 + a2) + 4 * a2), d2 = 16 * a2;
  double a = n2 * d1 - n1 * d2, b = 2 * (n2 * d0 - n0 * d2);
  double d = n1 * d0 - n0 * d1;
  double points[4] = {0, 1, 2, 2};
  if (fabs(a) < 1e-24) {
    if (fabs(b) > 1e-24)
      points[2] = -d / b;
  } else {
    double discriminant = b * b - 4 * a * d;
    if (discriminant >= 0) {
      double q = -0.5 * (b + copysign(sqrt(discriminant), b));
      points[2] = q / a;
      points[3] = q ? d / q : -b / (2 * a);
    }
  }
  double maximum = 1;
  for (unsigned i = 0; i < 4; ++i)
    if (points[i] >= 0 && points[i] <= 1)
      maximum = fmax(maximum, magnitude_squared(c, 1 - 2 * points[i]));
  return sqrt(maximum);
}

bool software_eq_design(const software_eq_config_t *config, uint32_t rate,
                        software_eq_design_t *design) {
  if (!software_eq_validate(config) || (rate != 44100 && rate != 48000))
    return false;
  memset(design, 0, sizeof(*design));
  design->sample_rate = rate;
  double attenuation = 0;
  for (unsigned i = 0; i < SOFTWARE_EQ_BANDS; ++i) {
    const software_eq_band_t *b = &config->bands[i];
    design->coefficients[i].b0 = 1;
    if (!b->enabled || (b->type < SOFTWARE_EQ_HIGH_PASS && b->gain_db == 0))
      continue;
    if (!design_band(b, rate, &design->coefficients[i]))
      return false;
    double peak = section_peak(&design->coefficients[i]);
    if (!isfinite(peak) || peak < 1)
      return false;
    attenuation += 20 * log10(peak);
    design->enabled_mask |= (uint16_t)(1U << i);
  }
  design->flat = !design->enabled_mask;
  design->headroom_db = (float)-attenuation;
  design->scale = (float)pow(10, -attenuation / 20);
  return isfinite(design->scale);
}

double software_eq_response(const software_eq_design_t *design, double hz,
                            bool with_headroom) {
  double result = with_headroom ? design->headroom_db : 0;
  double cosine = cos(2 * EQ_PI * hz / design->sample_rate);
  for (unsigned i = 0; i < SOFTWARE_EQ_BANDS; ++i)
    if (design->enabled_mask & (1U << i))
      result +=
          10 * log10(fmax(1e-30,
                          magnitude_squared(&design->coefficients[i], cosine)));
  return result;
}

void software_eq_engine_init(software_eq_engine_t *engine,
                             const software_eq_design_t *design) {
  memset(engine, 0, sizeof(*engine));
  engine->current.design = *design;
  engine->protection_gain = 1;
}

void software_eq_engine_update(software_eq_engine_t *engine,
                               const software_eq_design_t *design) {
  if (!memcmp(&engine->current.design, design, sizeof(*design)))
    return;
  if (engine->current.design.sample_rate != design->sample_rate) {
    software_eq_engine_init(engine, design);
    return;
  }
  memset(&engine->next, 0, sizeof(engine->next));
  engine->next.design = *design;
  engine->fade_position = 0;
  engine->fade_frames = design->sample_rate / 100;
}

void software_eq_engine_reset(software_eq_engine_t *engine) {
  if (engine->fade_frames)
    engine->current = engine->next;
  memset(engine->current.state, 0, sizeof(engine->current.state));
  memset(&engine->next, 0, sizeof(engine->next));
  engine->fade_frames = engine->fade_position = 0;
  engine->protection_gain = 1;
}

static float chain_sample(software_eq_chain_t *chain, unsigned channel,
                          float input) {
  float x = input * chain->design.scale;
  for (unsigned i = 0; i < SOFTWARE_EQ_BANDS; ++i) {
    if (!(chain->design.enabled_mask & (1U << i)))
      continue;
    const software_eq_coeff_t *c = &chain->design.coefficients[i];
    float *s = chain->state[i][channel];
    float y = c->b0 * x + s[0];
    s[0] = c->b1 * x - c->a1 * y + s[1];
    s[1] = c->b2 * x - c->a2 * y;
    if (fabsf(s[0]) < 1e-20f)
      s[0] = 0;
    if (fabsf(s[1]) < 1e-20f)
      s[1] = 0;
    x = y;
  }
  return x;
}

void software_eq_engine_process(software_eq_engine_t *engine, int16_t *pcm,
                                size_t frames) {
  if (engine->current.design.flat && !engine->fade_frames)
    return; /* Original mode is sample-for-sample transparent. */
  float release =
      1 - expf(-1.0f / (0.05f * engine->current.design.sample_rate));
  for (size_t frame = 0; frame < frames; ++frame) {
    float out[2];
    for (unsigned ch = 0; ch < 2; ++ch) {
      float input = pcm[frame * 2 + ch] * (1.0f / 32768);
      out[ch] = chain_sample(&engine->current, ch, input);
      if (engine->fade_frames) {
        float next = chain_sample(&engine->next, ch, input);
        float mix = (float)(engine->fade_position + 1) / engine->fade_frames;
        out[ch] += (next - out[ch]) * mix;
      }
      if (!isfinite(out[ch])) {
        out[ch] = 0;
        ++engine->invalid_samples;
        memset(engine->current.state, 0, sizeof(engine->current.state));
        memset(engine->next.state, 0, sizeof(engine->next.state));
      }
    }
    float peak = fmaxf(fabsf(out[0]), fabsf(out[1]));
    float target = peak > (32767.0f / 32768) ? (32767.0f / 32768) / peak : 1;
    if (target < engine->protection_gain) {
      engine->protection_gain = target;
      ++engine->limited_frames;
    } else {
      engine->protection_gain += (target - engine->protection_gain) * release;
    }
    for (unsigned ch = 0; ch < 2; ++ch) {
      float value = out[ch] * engine->protection_gain * 32768;
      value = fmaxf(-32768, fminf(32767, value));
      pcm[frame * 2 + ch] = (int16_t)lrintf(value);
    }
    if (engine->fade_frames && ++engine->fade_position >= engine->fade_frames) {
      engine->current = engine->next;
      engine->fade_frames = engine->fade_position = 0;
      engine->protection_gain = 1;
    }
  }
}
