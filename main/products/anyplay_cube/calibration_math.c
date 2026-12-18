#include "calibration_math.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

/* Count density per word, then filter at 64 kHz before decimating by four.
 * Popcount is independent of the order of the bits in an I2S DMA word. */
static int8_t pdm_density(uint16_t bits) {
  bits -= (bits >> 1) & 0x5555;
  bits = (bits & 0x3333) + ((bits >> 2) & 0x3333);
  bits = (bits + (bits >> 4)) & 0x0f0f;
  return (int8_t)((bits & 0xff) + (bits >> 8) - 8);
}

void cube_pdm_to_pcm(cube_pdm_filter_t *filter, const uint16_t *raw,
                     int16_t *stereo, size_t frames) {
  /* Three cascaded four-word moving averages. The symmetric FIR has gain
   * 64 and carries six words across DMA reads. Either L/R strap can be used. */
  for (size_t i = 0; i < frames; ++i) {
    for (unsigned ch = 0; ch < 2; ++ch) {
      int8_t *d = filter->density[ch];
      memmove(d, d + 4, 6);
      for (unsigned j = 0; j < CUBE_PDM_WORDS_PER_SAMPLE; ++j)
        d[6 + j] = pdm_density(raw[2 * j + ch]);
      int value = d[0] + d[9] + 3 * (d[1] + d[8]) + 6 * (d[2] + d[7]) +
                  10 * (d[3] + d[6]) + 12 * (d[4] + d[5]);
      value *= 64;
      stereo[2 * i + ch] = value > INT16_MAX ? INT16_MAX : (int16_t)value;
    }
    raw += 2 * CUBE_PDM_WORDS_PER_SAMPLE;
  }
}

float cube_probe(float t, bool quadrature) {
  if (t < 0 || t >= CUBE_PROBE_SECONDS)
    return 0;
  float window = .5f - .5f * cosf(6.28318530718f * t / CUBE_PROBE_SECONDS);
  float phase = 6.28318530718f * (700.f * t + 17968.75f * t * t);
  return window * (quadrature ? cosf(phase) : sinf(phase));
}

static float score(const int16_t *pcm, size_t at, unsigned channel,
                   const int16_t *ref, const int16_t *quad, float ref_energy) {
  /* The search scores millions of samples. Keep the inner loop integer on
   * cores without an FPU. Each individual product fits in 32 bits. */
  int32_t sum = 0;
  int64_t squares = 0, in_phase = 0, quadrature = 0;
  unsigned clipped = 0;
  for (unsigned i = 0; i < CUBE_PROBE_SAMPLES; ++i) {
    int32_t v = pcm[(at + i) * 2 + channel];
    sum += v;
    squares += v * v;
    in_phase += v * ref[i];
    quadrature += v * quad[i];
    if (v >= 32760 || v <= -32760)
      ++clipped;
  }
  float energy = (float)(squares - (int64_t)sum * sum / CUBE_PROBE_SAMPLES);
  if (energy < CUBE_PROBE_SAMPLES * 400.f || clipped > 10)
    return 0;
  float a = (float)in_phase, b = (float)quadrature;
  return sqrtf((a * a + b * b) / (energy * ref_energy));
}

bool cube_probe_find(const int16_t *pcm, size_t frames, size_t first,
                     size_t last, float *frame, float *confidence) {
  if (!pcm || frames < CUBE_PROBE_SAMPLES || first > last ||
      last > frames - CUBE_PROBE_SAMPLES)
    return false;
  int16_t *ref = malloc(CUBE_PROBE_SAMPLES * 2 * sizeof(int16_t));
  if (!ref)
    return false;
  int16_t *quad = ref + CUBE_PROBE_SAMPLES;
  int64_t energy = 0;
  for (unsigned i = 0; i < CUBE_PROBE_SAMPLES; ++i) {
    ref[i] = (int16_t)(32767.f * cube_probe((float)i / CUBE_MIC_RATE, false));
    quad[i] = (int16_t)(32767.f * cube_probe((float)i / CUBE_MIC_RATE, true));
    energy += ref[i] * ref[i];
  }
  float best = 0, second = 0;
  size_t peak = first;
  unsigned selected = 0;
  for (unsigned channel = 0; channel < 2; ++channel) {
    for (size_t at = first; at <= last; at += 4) {
#ifdef ESP_PLATFORM
      if (!((at - first) % 512))
        vTaskDelay(1);
#endif
      float value = score(pcm, at, channel, ref, quad, energy);
      if (value > best) {
        best = value;
        peak = at;
        selected = channel;
      }
    }
  }
  size_t lower = peak > first + 4 ? peak - 4 : first;
  size_t upper = peak + 4 < last ? peak + 4 : last;
  for (size_t at = lower; at <= upper; ++at) {
    float value = score(pcm, at, selected, ref, quad, energy);
    if (value > best) {
      best = value;
      peak = at;
    }
  }
  for (size_t at = first; at <= last; at += 16) {
    if (at + 320 >= peak && at <= peak + 320)
      continue;
    float value = score(pcm, at, selected, ref, quad, energy);
    if (value > second)
      second = value;
  }
  free(ref);
  *frame = (float)peak;
  *confidence = best;
  return best >= .35f && best >= second * 1.35f;
}

bool cube_calibration_offset(const float delay[3], int32_t *offset) {
  float lo = delay[0], hi = delay[0], sum = 0;
  for (unsigned i = 0; i < 3; ++i) {
    if (!isfinite(delay[i]) || delay[i] < 0 || delay[i] > 1000)
      return false;
    if (delay[i] < lo)
      lo = delay[i];
    if (delay[i] > hi)
      hi = delay[i];
    sum += delay[i];
  }
  if (hi - lo > 15)
    return false;
  *offset = -(int32_t)roundf(sum - lo - hi);
  return true;
}
