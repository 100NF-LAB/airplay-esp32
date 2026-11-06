#pragma once
#include "esp_http_server.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void cube_calibration_init(void);
bool cube_calibration_active(void);
/* Called only by the existing I2S writer; no second output task. */
bool cube_calibration_fill(int16_t *stereo, size_t frames, uint32_t rate,
                           bool source_has_pcm);
void cube_calibration_output_mark(int64_t first_sample_us);
void cube_calibration_output_ready(bool ready);
esp_err_t cube_calibration_get(httpd_req_t *req);
esp_err_t cube_calibration_post(httpd_req_t *req);
