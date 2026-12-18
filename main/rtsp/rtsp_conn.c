// SPDX-FileCopyrightText: 2026 airplay-esp32 contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rtsp_conn.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "audio_receiver.h"
#include "esp_log.h"
#include "ptp_clock.h"
#include "playback_events.h"
#include "settings.h"
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE) || defined(CONFIG_PRODUCT_DSPBOX_PRO)
#include "night_mode.h"
#endif

static const char *TAG = "rtsp_conn";

rtsp_conn_t *rtsp_conn_create(void) {
  rtsp_conn_t *conn = calloc(1, sizeof(rtsp_conn_t));
  if (!conn) {
    return NULL;
  }

  // Load saved volume or use default
  float saved_volume;
  (void)settings_get_volume(&saved_volume);
  conn->volume_db = saved_volume;
  // Apply volume curve
  if (saved_volume <= -30.0f) {
    conn->volume_q15 = 0;
  } else if (saved_volume >= 0.0f) {
    conn->volume_q15 = 32768;
  } else {
    float normalized = (saved_volume + 30.0f) / 30.0f;
    conn->volume_q15 = (int32_t)(normalized * normalized * 32768.0f);
  }

  ESP_LOGI(TAG, "New conn: starting volume=%.2f dB (q15=%ld)", conn->volume_db,
           (long)conn->volume_q15);

  conn->data_socket = -1;
  conn->control_socket = -1;
  conn->event_socket = -1;

  return conn;
}

void rtsp_conn_free(rtsp_conn_t *conn) {
  if (!conn) {
    return;
  }

  // Persist volume at disconnect
  settings_persist_volume();

  // Cleanup any resources
  rtsp_conn_cleanup(conn);

  // Free HAP session if present
  if (conn->hap_session) {
    hap_session_free(conn->hap_session);
    conn->hap_session = NULL;
  }

  free(conn);
}

void rtsp_conn_reset_stream(rtsp_conn_t *conn) {
  if (!conn) {
    return;
  }

  // Reset stream state but keep session alive
  conn->stream_active = false;
  conn->stream_paused = true; // Paused, not fully torn down

  // Keep ports allocated for quick resume
  // Don't clear: data_port, control_port, timing_port, event_port
}

void rtsp_conn_cleanup(rtsp_conn_t *conn) {
  if (!conn) {
    return;
  }

  // Note: audio_receiver_stop() is NOT called here — it is a global operation
  // and must be managed by the caller (rtsp_server cleanup / handle_teardown)
  // to avoid killing a new session's audio during client replacement.

  // Close sockets
  if (conn->data_socket >= 0) {
    close(conn->data_socket);
    conn->data_socket = -1;
  }
  if (conn->control_socket >= 0) {
    close(conn->control_socket);
    conn->control_socket = -1;
  }
  if (conn->event_socket >= 0) {
    close(conn->event_socket);
    conn->event_socket = -1;
  }

  // Reset stream state
  conn->stream_active = false;
  conn->stream_paused = false;
  conn->data_port = 0;
  conn->control_port = 0;
  conn->timing_port = 0;
  conn->event_port = 0;
  conn->buffered_port = 0;

  // Clear PTP clock for fresh sync on next connection
  ptp_clock_clear();

  // Reset encryption state
  conn->encrypted_mode = false;
}

void rtsp_conn_set_volume(rtsp_conn_t *conn, float volume_db) {
  if (!conn) {
    return;
  }

  conn->volume_db = volume_db;
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE) || defined(CONFIG_PRODUCT_DSPBOX_PRO)
  /* This setter is entered by a new source/button volume request. Cached
   * settings replay and status polling must not release a post-night hold. */
  night_mode_user_volume_changed();
#endif

  // AirPlay volume: 0 dB = max, -30 dB = mute
  // Use squared curve for better perceptual control
  if (volume_db <= -30.0f) {
    conn->volume_q15 = 0;
  } else if (volume_db >= 0.0f) {
    conn->volume_q15 = 32768;
  } else {
    // Map -30..0 to 0..1, then square for perceptual curve
    float normalized = (volume_db + 30.0f) / 30.0f;
    float curved = normalized * normalized;
    conn->volume_q15 = (int32_t)(curved * 32768.0f);
  }

  // Update cached volume + DAC (NVS persisted at disconnect)
  settings_set_volume(volume_db);

  // Notify observers (e.g. the display) so a volume overlay can show the new
  // level. Linear percent mirrors playback_control's db_to_dacp_percent so the
  // OLED matches the sender's AirPlay slider.
  playback_event_data_t ev = {0};
  if (volume_db <= -30.0f) {
    ev.volume.volume_percent = 0;
  } else if (volume_db >= 0.0f) {
    ev.volume.volume_percent = 100;
  } else {
    ev.volume.volume_percent =
        (uint8_t)(((volume_db + 30.0f) / 30.0f) * 100.0f + 0.5f);
  }
  playback_events_emit(PLAYBACK_SOURCE_AIRPLAY, PLAYBACK_EVENT_VOLUME, &ev);
}

int32_t rtsp_conn_get_volume_q15(rtsp_conn_t *conn) {
  if (!conn) {
    return 32768; // Default full volume
  }
  return conn->volume_q15;
}
