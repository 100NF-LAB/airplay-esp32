#pragma once

#include "software_eq_dsp.h"
#include "esp_err.h"

/* Initialize after NVS, before audio. All functions are Cube-only. */
esp_err_t software_eq_init(void);
/* Nonblocking rate mailbox. ESP_ERR_NOT_FINISHED means the control task is
 * preparing coefficients. Poll until ESP_OK BEFORE processing the new rate. */
esp_err_t software_eq_set_sample_rate(uint32_t sample_rate);
bool software_eq_sample_rate_ready(uint32_t sample_rate);
/* One audio-task owner, after resampling and before volume/channel routing. */
void software_eq_process(int16_t *pcm, size_t stereo_frames);
void software_eq_reset(void);

#define SOFTWARE_EQ_CONFLICT    0x7601
#define SOFTWARE_EQ_LEASE_MS    30000
#define SOFTWARE_EQ_TIMING_BINS 16

typedef struct {
  uint32_t blocks, max_us, max_us_per_128_frames;
  /* Upper bounds in us per 128 stereo frames: 1,2,4,...,16384,overflow. */
  uint32_t histogram[SOFTWARE_EQ_TIMING_BINS];
} software_eq_timing_t;

typedef struct {
  software_eq_config_t config, saved;
  software_eq_band_t custom[SOFTWARE_EQ_BANDS];
  software_eq_design_t design;
  uint32_t revision, generation, applied_generation;
  uint32_t remaining_ms, limited_frames, invalid_samples;
  uint32_t preview_sequence;
  char preview_client[65];
  software_eq_timing_t steady_timing, crossfade_timing;
  bool preview, storage_error;
} software_eq_status_t;

esp_err_t software_eq_get_status(software_eq_status_t *status);
esp_err_t software_eq_acquire(const char *client, uint32_t revision,
                              char token[17]);
esp_err_t software_eq_preview(const char *token, uint32_t sequence,
                              const software_eq_config_t *config);
esp_err_t software_eq_heartbeat(const char *token);
esp_err_t software_eq_cancel(const char *token);
esp_err_t software_eq_save(const char *token, uint32_t sequence,
                           const software_eq_config_t *config);
