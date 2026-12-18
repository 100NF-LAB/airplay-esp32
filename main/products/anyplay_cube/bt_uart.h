#pragma once

#include "cJSON.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* All HTTP calls are bounded cache/queue operations; never wait for UART. */
esp_err_t bt_uart_init(void);
bool bt_uart_enabled(void);
/* Caller owns returned JSON. kind: status, devices, diagnostics, settings,
 * operation. key: discovered/bonded, diagnostic section, or decimal host ID. */
cJSON *bt_uart_get_cache(const char *kind, const char *key);
/* Copies args, allocates host operation ID. action uses UART command names,
 * plus settings.set, keep_awake.toggle, reconnect_last and retry.
 * Local intents never add UART protocol commands. */
esp_err_t bt_uart_submit(const char *action, const cJSON *args, uint32_t *id);
/* Release exclusive recovery after failure; success ends with S3 restart. */
void bt_uart_recovery_cancel(void);
/* Nonblocking intent updates, safe from audio/RTSP callbacks. */
void bt_uart_set_playing(bool playing);
/* Existing I2S writer only: replace idle input with zeros for keep-awake.
 * Calibration calls take priority and must skip this helper. */
bool bt_uart_fill_idle_silence(int16_t *stereo, size_t frames,
                               bool calibration_pcm);
/* Track metadata only; UINT32_MAX denotes unknown. Never changes audio timing.
 */
void bt_uart_track_update(const char *title, bool has_progress,
                          uint32_t position_ms, uint32_t duration_ms);
/* NULL leaves a text field unchanged; an empty string explicitly clears it. */
void bt_uart_media_update(const char *title, const char *artist,
                          const char *album, bool has_progress,
                          uint32_t position_ms, uint32_t duration_ms);
void bt_uart_track_reset(void);
void bt_uart_volume_changed(float airplay_db);
/* Successful I2S writes publish output health without waiting for control. */
void bt_uart_output_progress(uint32_t sample_rate, uint8_t slot_bits);
/* Route gate stops media without disconnecting the paired Bluetooth speaker. */
void bt_uart_set_output_enabled(bool enabled);
bool bt_uart_output_quiet(void);
/* Background cloud/update worker only: HTTP handlers must never call this. */
esp_err_t bt_uart_cloud_call(const char *action, const cJSON *args,
                              cJSON **result, uint32_t timeout_ms);
void bt_uart_set_maintenance(bool enabled);
