#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CUBE_MIC_RATE             16000
#define CUBE_PROBE_SECONDS        0.064f
#define CUBE_PROBE_SAMPLES        1024
#define CUBE_PDM_WORDS_PER_SAMPLE 4
#define CUBE_PDM_RATE (CUBE_MIC_RATE * 16 * CUBE_PDM_WORDS_PER_SAMPLE)

/* Each stereo pair of words carries 16 raw bits from each microphone slot. */
typedef struct {
  int8_t density[2][10];
} cube_pdm_filter_t;

void cube_pdm_to_pcm(cube_pdm_filter_t *filter, const uint16_t *raw,
                     int16_t *stereo, size_t frames);
float cube_probe(float seconds, bool quadrature);
/* Stereo capture supports either static microphone L/R strap. */
bool cube_probe_find(const int16_t *stereo, size_t frames, size_t first,
                     size_t last, float *frame, float *confidence);
bool cube_calibration_offset(const float delays_ms[3], int32_t *offset_ms);
