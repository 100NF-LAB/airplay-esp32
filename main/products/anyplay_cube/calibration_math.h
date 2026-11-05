#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CUBE_MIC_RATE      16000
#define CUBE_PROBE_SECONDS 0.064f
#define CUBE_PROBE_SAMPLES 1024
float cube_probe(float seconds, bool quadrature);
/* Stereo capture supports either static microphone L/R strap. */
bool cube_probe_find(const int16_t *stereo, size_t frames, size_t first,
                     size_t last, float *frame, float *confidence);
bool cube_calibration_offset(const float delays_ms[3], int32_t *offset_ms);
