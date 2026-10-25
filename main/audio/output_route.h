#pragma once
#include "cJSON.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

esp_err_t output_route_init(void);
esp_err_t output_route_set_auto(bool enabled);
/* Audio owner calls once before a PCM block. True means the route changed. */
bool output_route_update(void);
/* Transfers route-policy ownership between the idle manager and PCM task. */
void output_route_set_playback_active(bool active);
void output_route_report_gain(int32_t gain_q15);
bool output_route_is_usb(void);
bool output_route_is_transitioning(void);
uint32_t output_route_sample_rate(void);
cJSON *output_route_get_status(void);
