#include "calibration.h"
#include "calibration_math.h"
#include "indicators.h"
#include "audio_output.h"
#include "bt_uart.h"
#include "bt_output_policy.h"
#include "night_mode.h"
#include "settings.h"
#include "playback_events.h"
#include "rtsp_server.h"
#include "driver/i2s_pdm.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#ifdef CONFIG_ANYPLAY_CUBE_USB_HOST
#include "output_route.h"
#endif
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#define CAPTURE_FRAMES (CUBE_MIC_RATE * 5)
#ifdef CONFIG_IDF_TARGET_ESP32C5
// A raw stereo DMA frame contains two 16-bit words. Four DMA frames
// represent one stereo PCM frame. Keep the raw buffer local to this task.
#define MIC_DMA_FRAMES 320
#define MIC_PCM_FRAMES (MIC_DMA_FRAMES / CUBE_PDM_WORDS_PER_SAMPLE)
#define PROBE_FRAMES   ((CONFIG_OUTPUT_SAMPLE_RATE_HZ * 64 + 999) / 1000)
static const int16_t *probe_pcm;
#else
#define MIC_DMA_FRAMES 160
#define MIC_PCM_FRAMES MIC_DMA_FRAMES
#define PROBE_FRAMES   0
#endif
#define MIC_BLOCK_US (MIC_PCM_FRAMES * 1000000LL / CUBE_MIC_RATE)
_Static_assert(CAPTURE_FRAMES % MIC_PCM_FRAMES == 0, "whole capture blocks");
static const char *TAG = "cube_calibration";
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static bool active, cancelled, client_connected, output_ready, emitting;
bool cube_calibration_active(void) {
  portENTER_CRITICAL(&lock);
  bool busy = active;
  portEXIT_CRITICAL(&lock);
  return busy;
}
static bool capture_overflow;
static int64_t capture_first_end, tone_times[3], next_tone;
static unsigned tone_index, tone_frame;
static bool mark_pending;
static char phase[24] = "idle", error_code[40];
static float delays[3], confidence[3];
static int32_t saved_offset;
static uint32_t measured_conn;

static const cJSON *field(const cJSON *j, const char *key) {
  return cJSON_GetObjectItemCaseSensitive(j, key);
}
static bool text_is(const cJSON *j, const char *key, const char *value) {
  const cJSON *v = field(j, key);
  return cJSON_IsString(v) && !strcmp(v->valuestring, value);
}
static void set_phase(const char *value) {
  portENTER_CRITICAL(&lock);
  strlcpy(phase, value, sizeof(phase));
  portEXIT_CRITICAL(&lock);
}
static bool is_cancelled(void) {
  portENTER_CRITICAL(&lock);
  bool value = cancelled;
  portEXIT_CRITICAL(&lock);
  return value;
}
static void on_playback_event(playback_source_t source, playback_event_t event,
                              const playback_event_data_t *data, void *unused) {
  (void)source;
  (void)data;
  (void)unused;
  portENTER_CRITICAL(&lock);
  if (event == PLAYBACK_EVENT_CONNECTED || event == PLAYBACK_EVENT_PLAYING) {
    client_connected = true;
    if (active)
      cancelled = true;
  } else if (event == PLAYBACK_EVENT_DISCONNECTED) {
    client_connected = false;
  }
  portEXIT_CRITICAL(&lock);
}
void cube_calibration_init(void) {
  if (playback_events_register(on_playback_event, NULL) != 0)
    ESP_LOGE(TAG, "Could not register calibration source guard");
}
void cube_calibration_output_ready(bool ready) {
  portENTER_CRITICAL(&lock);
  output_ready = ready;
  if (!ready && active)
    cancelled = true;
  portEXIT_CRITICAL(&lock);
}

bool cube_calibration_fill(int16_t *pcm, size_t frames, uint32_t rate,
                           bool source_has_pcm) {
  portENTER_CRITICAL(&lock);
  bool use = active && !cancelled;
  if (use && source_has_pcm) {
    cancelled = true;
    use = false;
  }
  if (!use) {
    portEXIT_CRITICAL(&lock);
    return false;
  }
  bool tone = emitting && tone_index < 3 &&
              (tone_frame || esp_timer_get_time() >= next_tone);
  unsigned start = tone_frame;
  if (tone && !tone_frame)
    mark_pending = true;
#ifdef CONFIG_IDF_TARGET_ESP32C5
  // Copy the mono block while the task owns its storage. Expand it in-place
  // after releasing the lock, even if the measurement is cancelled meanwhile.
  size_t count = 0;
  if (tone && start < PROBE_FRAMES) {
    count = PROBE_FRAMES - start;
    if (count > frames)
      count = frames;
    memcpy(pcm, probe_pcm + start, count * sizeof(*pcm));
  }
#endif
  if (tone) {
    tone_frame += frames;
    if (tone_frame >= (unsigned)(rate * CUBE_PROBE_SECONDS)) {
      tone_frame = 0;
      ++tone_index;
      next_tone = esp_timer_get_time() + 1250000;
    }
  }
  portEXIT_CRITICAL(&lock);
#ifdef CONFIG_IDF_TARGET_ESP32C5
  for (size_t i = frames; i-- > 0;) {
    int16_t sample = i < count ? pcm[i] : 0;
    pcm[i * 2] = pcm[i * 2 + 1] = sample;
  }
#else
  for (size_t i = 0; i < frames; ++i) {
    int16_t sample =
        tone ? (int16_t)(4096.f * cube_probe((float)(start + i) / rate, false))
             : 0;
    pcm[i * 2] = pcm[i * 2 + 1] = sample;
  }
#endif
  return true;
}

void cube_calibration_output_mark(int64_t first_sample_us) {
  portENTER_CRITICAL(&lock);
  if (mark_pending && tone_index < 3) {
    tone_times[tone_index] = first_sample_us;
    mark_pending = false;
  }
  portEXIT_CRITICAL(&lock);
}

static bool rx_done(i2s_chan_handle_t channel, i2s_event_data_t *event,
                    void *arg) {
  (void)channel;
  (void)event;
  (void)arg;
  portENTER_CRITICAL_ISR(&lock);
  if (!capture_first_end)
    capture_first_end = esp_timer_get_time();
  portEXIT_CRITICAL_ISR(&lock);
  return false;
}
static bool rx_overflow(i2s_chan_handle_t channel, i2s_event_data_t *event,
                        void *arg) {
  (void)channel;
  (void)event;
  (void)arg;
  portENTER_CRITICAL_ISR(&lock);
  capture_overflow = true;
  portEXIT_CRITICAL_ISR(&lock);
  return false;
}

static bool bt_link(uint32_t *conn, bool require_stream) {
  cJSON *j = bt_uart_get_cache("status", NULL);
  const cJSON *summary = field(j, "summary");
  bool valid = cJSON_IsTrue(field(j, "online")) &&
               !cJSON_IsTrue(field(j, "configuring")) &&
               cJSON_IsTrue(field(j, "ready")) &&
               text_is(summary, "bt_state", "connected");
  const cJSON *id = field(summary, "conn_id");
  valid = valid && cJSON_IsNumber(id);
  if (valid && conn)
    *conn = (uint32_t)id->valuedouble;
  if (require_stream)
    valid = valid && text_is(summary, "stream_state", "running");
  cJSON_Delete(j);
  return valid;
}

static void calibration_task(void *unused) {
  (void)unused;
  const char *failure = NULL;
  i2s_chan_handle_t rx = NULL;
  int16_t *recording = NULL;
  bool rx_enabled = false;
  set_phase("warming_up");
  bt_uart_set_playing(true);
  /* Keep the existing audio task writing silence while A2DP primes/wakes. */
  int64_t deadline = esp_timer_get_time() + 15000000;
  uint32_t conn = 0;
  while (!bt_link(&conn, true) && esp_timer_get_time() < deadline &&
         !is_cancelled())
    vTaskDelay(pdMS_TO_TICKS(100));
  if (is_cancelled()) {
    failure = "CANCELLED";
    goto cleanup;
  }
  if (!bt_link(&conn, true) || conn != measured_conn) {
    failure = "BT_NOT_READY";
    goto cleanup;
  }
  /* Allow speaker DSP and buffers to settle before the three measurements. */
  for (unsigned i = 0; i < 20 && !is_cancelled(); ++i)
    vTaskDelay(pdMS_TO_TICKS(100));
  recording =
      heap_caps_calloc(CAPTURE_FRAMES * 2 + PROBE_FRAMES, sizeof(int16_t),
                       MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!recording) {
    failure = "NO_MEMORY";
    goto cleanup;
  }
  i2s_chan_config_t channel =
      I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  channel.dma_desc_num = 8;
  channel.dma_frame_num = MIC_DMA_FRAMES;
#ifdef CONFIG_IDF_TARGET_ESP32C5
  // Precompute the probe outside the playback task on the single-core C5.
  int16_t *probe = recording + CAPTURE_FRAMES * 2;
  for (size_t i = 0; i < PROBE_FRAMES; ++i) {
    float t = (float)i / CONFIG_OUTPUT_SAMPLE_RATE_HZ;
    probe[i] = (int16_t)(4096.f * cube_probe(t, false));
  }
  uint16_t raw[MIC_DMA_FRAMES * 2];
  cube_pdm_filter_t filter = {0};
#endif
  i2s_pdm_rx_config_t pdm = {
#ifdef CONFIG_IDF_TARGET_ESP32C5
      // I2S0 STD TX owns BCLK/WS. RX has a separate PDM clock and no
      // hardware decimator. There is no external MCLK on this board.
      .clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(CUBE_PDM_RATE),
      .slot_cfg = I2S_PDM_RX_SLOT_RAW_FMT_DEFAULT_CONFIG(
          I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
#else
      .clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(CUBE_MIC_RATE),
      .slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                 I2S_SLOT_MODE_STEREO),
#endif
      .gpio_cfg = {.clk = CONFIG_CUBE_PDM_CLK_GPIO,
                   .din = CONFIG_CUBE_PDM_DATA_GPIO},
  };
  esp_err_t err = i2s_new_channel(&channel, NULL, &rx);
  if (err == ESP_OK)
    err = i2s_channel_init_pdm_rx_mode(rx, &pdm);
  i2s_event_callbacks_t callbacks = {.on_recv = rx_done,
                                     .on_recv_q_ovf = rx_overflow};
  if (err == ESP_OK)
    err = i2s_channel_register_event_callback(rx, &callbacks, NULL);
  if (err == ESP_OK)
    err = i2s_channel_enable(rx);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "PDM init: %s", esp_err_to_name(err));
    failure = "MIC_INIT_FAILED";
    goto cleanup;
  }
  rx_enabled = true;
  cube_indicators_set_mic_active(true);
  set_phase("measuring");
  portENTER_CRITICAL(&lock);
#ifdef CONFIG_IDF_TARGET_ESP32C5
  probe_pcm = probe;
#endif
  emitting = true;
  next_tone = esp_timer_get_time() + 300000;
  portEXIT_CRITICAL(&lock);
  deadline = esp_timer_get_time() + 7000000;
  for (size_t frame = 0; frame < CAPTURE_FRAMES && !is_cancelled();
       frame += MIC_PCM_FRAMES) {
    int16_t *pcm = recording + frame * 2;
#ifdef CONFIG_IDF_TARGET_ESP32C5
    void *destination = raw;
#else
    void *destination = pcm;
#endif
    size_t bytes = 0;
    const size_t block_bytes = MIC_DMA_FRAMES * 2 * sizeof(int16_t);
    err = i2s_channel_read(rx, destination, block_bytes, &bytes, 200);
    if (err != ESP_OK || bytes != block_bytes ||
        esp_timer_get_time() > deadline) {
      failure = "MIC_READ_FAILED";
      goto cleanup;
    }
#ifdef CONFIG_IDF_TARGET_ESP32C5
    cube_pdm_to_pcm(&filter, raw, pcm, MIC_PCM_FRAMES);
#endif
  }
  i2s_channel_disable(rx);
  rx_enabled = false;
  cube_indicators_set_mic_active(false);
  portENTER_CRITICAL(&lock);
  emitting = false;
  int64_t capture_start = capture_first_end - MIC_BLOCK_US;
  bool overflow = capture_overflow;
  int64_t markers[3];
  memcpy(markers, tone_times, sizeof(markers));
  portEXIT_CRITICAL(&lock);
  if (is_cancelled() || overflow) {
    failure = overflow ? "MIC_OVERFLOW" : "CANCELLED";
    goto cleanup;
  }
  set_phase("analysing");
  float measured[3], scores[3];
  for (unsigned i = 0; i < 3; ++i) {
    if (!markers[i] || markers[i] < capture_start) {
      failure = "OUTPUT_NOT_READY";
      goto cleanup;
    }
    double origin = (markers[i] - capture_start) * (CUBE_MIC_RATE / 1000000.0);
    size_t first = (size_t)origin, last = first + CUBE_MIC_RATE;
    float peak;
    if (!cube_probe_find(recording, CAPTURE_FRAMES, first, last, &peak,
                         &scores[i])) {
      failure = "TEST_SOUND_NOT_DETECTED";
      goto cleanup;
    }
    measured[i] = (peak - origin) * (1000.f / CUBE_MIC_RATE);
    ESP_LOGI(TAG, "Probe %u: %.2f ms, confidence %.3f", i + 1, measured[i],
             scores[i]);
    vTaskDelay(1);
  }
  int32_t offset;
  if (!cube_calibration_offset(measured, &offset)) {
    failure = "MEASUREMENTS_INCONSISTENT";
    goto cleanup;
  }
  if (is_cancelled() || !bt_link(&conn, true) || conn != measured_conn) {
    failure = "BT_CHANGED";
    goto cleanup;
  }
  err = settings_set_audio_sync_offset_ms(offset);
  if (err != ESP_OK) {
    failure = "SAVE_FAILED";
    goto cleanup;
  }
  portENTER_CRITICAL(&lock);
  memcpy(delays, measured, sizeof(delays));
  memcpy(confidence, scores, sizeof(confidence));
  saved_offset = offset;
  portEXIT_CRITICAL(&lock);
cleanup:
  if (rx_enabled)
    i2s_channel_disable(rx);
  if (rx)
    i2s_del_channel(rx);
  cube_indicators_set_mic_active(false);
  portENTER_CRITICAL(&lock);
  emitting = false;
#ifdef CONFIG_IDF_TARGET_ESP32C5
  probe_pcm = NULL;
#endif
  /* Intent is set under the same guard as the RTSP source event. A newly
   * connected source keeps its own play intent and always wins. */
  if (!client_connected)
    bt_uart_set_playing(false);
  strlcpy(phase, failure ? "failed" : "done", sizeof(phase));
  strlcpy(error_code, failure ? failure : "", sizeof(error_code));
  active = false;
  portEXIT_CRITICAL(&lock);
  free(recording);
  ESP_LOGI(TAG, "Calibration %s%s%s", failure ? "failed" : "saved",
           failure ? ": " : "", failure ? failure : "");
  vTaskDelete(NULL);
}

esp_err_t cube_calibration_get(httpd_req_t *req) {
  cJSON *j = cJSON_CreateObject();
  char state[24], error[40];
  float times[3], scores[3];
  int32_t offset;
  bool busy;
  portENTER_CRITICAL(&lock);
  busy = active;
  memcpy(state, phase, sizeof(state));
  memcpy(error, error_code, sizeof(error));
  memcpy(times, delays, sizeof(times));
  memcpy(scores, confidence, sizeof(scores));
  offset = saved_offset;
  portEXIT_CRITICAL(&lock);
  cJSON_AddBoolToObject(j, "active", busy);
  cJSON_AddStringToObject(j, "state", state);
  cJSON_AddStringToObject(j, "error", error);
  cJSON_AddNumberToObject(j, "offset_ms", offset);
  cJSON *measurements = cJSON_AddArrayToObject(j, "measurements");
  if (!strcmp(state, "done"))
    for (unsigned i = 0; i < 3; ++i) {
      cJSON *item = cJSON_CreateObject();
      cJSON_AddNumberToObject(item, "delay_ms", times[i]);
      cJSON_AddNumberToObject(item, "confidence", scores[i]);
      cJSON_AddItemToArray(measurements, item);
    }
  char *body = cJSON_PrintUnformatted(j);
  cJSON_Delete(j);
  if (!body)
    return ESP_ERR_NO_MEM;
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  esp_err_t err = httpd_resp_sendstr(req, body);
  free(body);
  return err;
}

static esp_err_t reject(httpd_req_t *req, const char *code) {
  httpd_resp_set_status(req, "409 Conflict");
  httpd_resp_set_type(req, "application/json");
  char body[96];
  snprintf(body, sizeof(body), "{\"error\":\"%s\"}", code);
  return httpd_resp_sendstr(req, body);
}

esp_err_t cube_calibration_post(httpd_req_t *req) {
  if (req->content_len > 2)
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                               "Empty request expected");
  if (req->content_len) {
    char body[2];
    int got = httpd_req_recv(req, body, req->content_len);
    if (got != req->content_len || got != 2 || body[0] != '{' || body[1] != '}')
      return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                 "Empty object expected");
  }
#ifdef CONFIG_ANYPLAY_CUBE_USB_HOST
  if (output_route_is_usb())
    return reject(req, "BLUETOOTH_OUTPUT_REQUIRED");
#endif
  uint32_t conn = 0;
  if (!bt_link(&conn, false))
    return reject(req, "BT_NOT_READY");
  if (bt_output_policy_local_muted() || airplay_get_volume_q15() == 0 ||
      night_mode_limit_steps(100, 100) == 0)
    return reject(req, "OUTPUT_MUTED");
  portENTER_CRITICAL(&lock);
  bool allowed = !active && !client_connected && output_ready;
  if (allowed) {
    active = true;
    cancelled = false;
    emitting = false;
    capture_first_end = 0;
    capture_overflow = false;
    tone_index = tone_frame = 0;
    mark_pending = false;
    memset(tone_times, 0, sizeof(tone_times));
    measured_conn = conn;
    error_code[0] = 0;
    strlcpy(phase, "starting", sizeof(phase));
  }
  portEXIT_CRITICAL(&lock);
  if (!allowed)
    return reject(req, "AUDIO_BUSY_OR_OFFLINE");
  if (xTaskCreate(calibration_task, "cube_cal", 8192, NULL, 5, NULL) !=
      pdPASS) {
    portENTER_CRITICAL(&lock);
    active = false;
    strlcpy(phase, "failed", sizeof(phase));
    strlcpy(error_code, "NO_MEMORY", sizeof(error_code));
    portEXIT_CRITICAL(&lock);
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                               "NO_MEMORY");
  }
  httpd_resp_set_status(req, "202 Accepted");
  return cube_calibration_get(req);
}
