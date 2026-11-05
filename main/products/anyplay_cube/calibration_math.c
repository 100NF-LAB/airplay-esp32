#include "calibration_math.h"
#include <math.h>
#include <stdlib.h>
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

float cube_probe(float t, bool quadrature) {
  if (t < 0 || t >= CUBE_PROBE_SECONDS)
    return 0;
  float window = .5f - .5f * cosf(6.28318530718f * t / CUBE_PROBE_SECONDS);
  float phase = 6.28318530718f * (700.f * t + 17968.75f * t * t);
  return window * (quadrature ? cosf(phase) : sinf(phase));
}

static float score(const int16_t *pcm, size_t at, unsigned channel,
                   const float *ref, const float *quad, float ref_energy) {
  float sum = 0, energy = 0, a = 0, b = 0;
  unsigned clipped = 0;
  for (unsigned i = 0; i < CUBE_PROBE_SAMPLES; ++i) {
    float v = pcm[(at + i) * 2 + channel];
    sum += v;
    energy += v * v;
    a += v * ref[i];
    b += v * quad[i];
    if (fabsf(v) >= 32760)
      ++clipped;
  }
  energy -= sum * sum / CUBE_PROBE_SAMPLES;
  if (energy < CUBE_PROBE_SAMPLES * 400.f || clipped > 10)
    return 0;
  return sqrtf((a * a + b * b) / (energy * ref_energy));
}

bool cube_probe_find(const int16_t *pcm, size_t frames, size_t first,
                     size_t last, float *frame, float *confidence) {
  if (!pcm || frames < CUBE_PROBE_SAMPLES || first > last ||
      last > frames - CUBE_PROBE_SAMPLES)
    return false;
  float *ref = malloc(CUBE_PROBE_SAMPLES * 2 * sizeof(float));
  if (!ref)
    return false;
  float *quad = ref + CUBE_PROBE_SAMPLES, energy = 0;
  for (unsigned i = 0; i < CUBE_PROBE_SAMPLES; ++i) {
    ref[i] = cube_probe((float)i / CUBE_MIC_RATE, false);
    quad[i] = cube_probe((float)i / CUBE_MIC_RATE, true);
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
