/**
 * External Bluetooth SoC (BP1048-class) UART control — implementation.
 *
 * See bt_soc_uart.h and bp1048/uart_protocol.md.
 *
 * Features:
 *   - Boot probe (≤3 s): fatal OLED if SoC offline
 *   - One-shot boot mode preference: USB > AUX > Bluetooth
 *   - Periodic status poll (mode + volume + EQ index) and media poll (0xEB)
 *     in BT/USB/TF; EQ profile names via 0xF1 (OLED: splash → effect → mode)
 *   - SoC power sense: BP1048 TX (ESP RX) held LOW = powered off → show
 *     已关机/POWER OFF, blank OLED, stop WiFi/AirPlay/LED; 1 Hz sense until
 *     TX returns HIGH, then replay boot UI
 *   - AirPlay coexistence: switch to optical/coaxial S/PDIF on connect;
 *     manual SoC mode change away from S/PDIF pauses AirPlay and follows
 *     the local UI; AirPlay PLAYING reclaims S/PDIF
 */

#include "bt_soc_uart.h"
#include "volume_protection.h"
#include "night_mode.h"

#include "audio_receiver.h"
#include "dac.h"
#include "dacp_client.h"
#include "display.h"
#include "gbk_utf8.h"
#include "power_save.h"
#include "playback_events.h"
#include "settings.h"
#include "spiram_task.h"

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <stdio.h>
#include <strings.h>
#include <string.h>

static const char *TAG = "bp1048";

#define BP1048_UART_NUM   UART_NUM_1
#define BP1048_UART_BAUD  115200
#define BP1048_RX_BUF_LEN 256
#define BP1048_BUF_LEN    256

#define BP1048_FRAME_START1 0xA5
#define BP1048_FRAME_START2 0x5A
#define BP1048_FRAME_END    0x16

#define BP1048_CMD_MEDIA   0xEB
#define BP1048_CMD_MODES   0xEF
#define BP1048_CMD_EQ_LIST 0xF1
#define BP1048_CMD_CONTROL 0xF0
#define BP1048_CMD_STATUS  0xF8
#define BP1048_CTRL_VOLUME 0x00
#define BP1048_CTRL_MODE   0x11

#define BP1048_MODE_AUX     3
#define BP1048_MODE_TF      4
#define BP1048_MODE_UDISK   5
#define BP1048_MODE_BT      6
#define BP1048_MODE_USB_SND 10
#define BP1048_MODE_OPTICAL 13
#define BP1048_MODE_COAXIAL 14

#define BP1048_ACK_TIMEOUT_MS   100
#define BP1048_MEDIA_TIMEOUT_MS 250 /* media frames can be long (GBK title) */
#define BP1048_VOL_MUTEX_MS     200
#define BP1048_PROBE_MS         3000
#define BP1048_POLL_STATUS_MS   100  /* volume / mode / EQ — keep UI snappy */
#define BP1048_POLL_MEDIA_MS    250  /* title/album/progress */
#define BP1048_POLL_OFFLINE_MS  1000 /* RX sense while SoC is powered off */
#define BP1048_RX_LOW_MS        200  /* sustained LOW on SoC TX = powered off */

#define BP1048_VOL_MIN_DB (-30.0f)
#define BP1048_VOL_MAX_DB 0.0f
#define BP1048_VOL_MAX    32

#define BP1048_RESTORE_IDLE_MS 3000
#define BP1048_MODE_SETTLE_MS  600  /* ignore SoC mode echo after set_mode */
#define BP1048_MEDIA_IDLE_MS   5000 /* No metadata: return to standby. */
#define BP1048_QUEUE_LEN       8
#define BP1048_TASK_STACK      6144
#define BP1048_TASK_PRIO       5
#define BP1048_EQ_MAX          16
#define BP1048_EQ_NAME_LEN     40

typedef enum {
  BP1048_EVT_ACTIVE, // AirPlay connected / playing — ensure S/PDIF
  BP1048_EVT_HOLD,   // AirPlay paused — cancel restore only, do not reclaim
  BP1048_EVT_DISCONNECTED,
} bp1048_event_t;

typedef enum {
  BP1048_IDLE = 0,
  BP1048_SPDIF,
  BP1048_RESTORE_WAIT,
} bp1048_state_t;

static SemaphoreHandle_t s_mutex = NULL;
static QueueHandle_t s_queue = NULL;
static TaskHandle_t s_task = NULL;

static uint8_t s_saved_mode = 0;
static uint8_t s_saved_vol = 0;
static bool s_have_saved = false;
static uint8_t s_last_vol = 0xFF; // last volume we wrote
static int64_t s_volume_command_us;
static uint8_t s_polled_vol = 0xFF;  // last volume read from SoC
static uint8_t s_polled_mode = 0xFF; // last mode read from SoC
static uint8_t s_polled_eq = 0xFF;   // last EQ profile index (0-based)
static uint8_t s_eq_count = 0;
static char s_eq_names[BP1048_EQ_MAX][BP1048_EQ_NAME_LEN];
static uint8_t s_expect_mode = 0xFF; // mode we commanded; ignore poll flaps
static int64_t s_mode_settle_us = 0; // until then, trust s_expect_mode
static bool s_online = false;
static bool s_boot_mode_done = false;
static uint8_t s_title_ver = 0xFF;
static uint8_t s_album_ver = 0xFF;
static bool s_media_playing = false;
static bool s_media_session = false;     // BT now-playing UI active on OLED
static int64_t s_last_media_info_us = 0; // last time we had title/artist/album
static bool s_bt_media_display = false;  // WebUI experimental; default off
static bool s_soc_powered = true;        // BP1048 TX (ESP RX) high = on
static int64_t s_rx_low_since_us = 0;    // 0 = not currently observing LOW

static void emit_local(playback_event_t event,
                       const playback_event_data_t *data) {
  playback_events_emit(PLAYBACK_SOURCE_BLUETOOTH, event, data);
}

static void boot_prefer_mode(void);
static void end_media_session(const char *reason);
static void enter_soc_power_off(void);
static esp_err_t bp1048_set_volume(uint8_t v, bool force);
static void emit_volume_percent(uint8_t pct);

static uint8_t db_to_bp1048_vol(float db) {
  if (db <= BP1048_VOL_MIN_DB) {
    return 0;
  }
  if (db >= BP1048_VOL_MAX_DB) {
    return BP1048_VOL_MAX;
  }
  float f = (db - BP1048_VOL_MIN_DB) / (BP1048_VOL_MAX_DB - BP1048_VOL_MIN_DB) *
            BP1048_VOL_MAX;
  return (uint8_t)(f + 0.5f);
}

static uint8_t bp1048_vol_to_percent(uint8_t v) {
  if (v >= BP1048_VOL_MAX) {
    return 100;
  }
  return (uint8_t)((v * 100u + BP1048_VOL_MAX / 2) / BP1048_VOL_MAX);
}

/** Persisted protection percentage; an unset value preserves full range. */
static uint8_t volume_protect_percent(void) {
  uint8_t pct = 100;
  if (settings_get_volume_protection(&pct) != ESP_OK) {
    pct = 100; // unset = no limit
  }
  return pct;
}

/**
 * On mode switch, pull volume down if it exceeds the protection ceiling.
 * Returns the (possibly reduced) step; does not write the SoC by itself.
 */
static uint8_t apply_mode_volume_protect(uint8_t v) {
  uint8_t max_v = dspbox_protect_mode_volume(v, volume_protect_percent());
  if (v <= max_v) {
    return v;
  }
  ESP_LOGI(TAG, "volume protect on mode switch: %u -> %u/32 (cap)", v, max_v);
  return max_v;
}

/** If polled/restored volume is above the cap, write the capped value to SoC.
 */
static void enforce_volume_protect(uint8_t *vol_io) {
  if (!vol_io) {
    return;
  }
  uint8_t capped = apply_mode_volume_protect(*vol_io);
  if (capped == *vol_io) {
    return;
  }
  if (bp1048_set_volume(capped, true) == ESP_OK) {
    emit_volume_percent(bp1048_vol_to_percent(capped));
    *vol_io = capped;
  }
}

static const char *mode_name(uint8_t m) {
  switch (m) {
  case BP1048_MODE_AUX:
    return "AUX";
  case BP1048_MODE_TF:
    return "TF";
  case BP1048_MODE_UDISK:
    return "UDisk";
  case BP1048_MODE_BT:
    return "BT";
  case BP1048_MODE_USB_SND:
    return "USB";
  case BP1048_MODE_OPTICAL:
    return "optical";
  case BP1048_MODE_COAXIAL:
    return "coaxial";
  default:
    return "other";
  }
}

static bool is_spdif_mode(uint8_t m) {
  return m == BP1048_MODE_OPTICAL || m == BP1048_MODE_COAXIAL;
}

/** BT music mode — only source that drives OLED now-playing via 0xEB. */
static bool is_bt_media_mode(uint8_t m) {
  return m == BP1048_MODE_BT;
}

static display_input_mode_t mode_to_display(uint8_t m) {
  if (is_spdif_mode(m)) {
    return DISPLAY_INPUT_AIRPLAY;
  }
  switch (m) {
  case BP1048_MODE_BT:
    return DISPLAY_INPUT_BT;
  case BP1048_MODE_UDISK:
  case BP1048_MODE_USB_SND:
    return DISPLAY_INPUT_USB;
  case BP1048_MODE_AUX:
    return DISPLAY_INPUT_AUX;
  default:
    return DISPLAY_INPUT_NONE;
  }
}

static esp_err_t send_frame(uint8_t control, const uint8_t *data, uint8_t len) {
  uint8_t frame[8];
  if (len > 3) {
    return ESP_FAIL;
  }
  frame[0] = BP1048_FRAME_START1;
  frame[1] = BP1048_FRAME_START2;
  frame[2] = control;
  frame[3] = len;
  if (len > 0 && data) {
    memcpy(&frame[4], data, len);
  }
  frame[4 + len] = BP1048_FRAME_END;
  int written = uart_write_bytes(BP1048_UART_NUM, frame, (size_t)(5 + len));
  return (written == (int)(5 + len)) ? ESP_OK : ESP_FAIL;
}

static bool read_one(uint8_t *out, TickType_t ticks) {
  return uart_read_bytes(BP1048_UART_NUM, out, 1, ticks) == 1;
}

static int recv_frame(uint8_t *control, uint8_t *data, TickType_t timeout) {
  uint8_t b;
  bool have_first = false;
  while (true) {
    if (!read_one(&b, timeout)) {
      return -1;
    }
    if (!have_first) {
      if (b == BP1048_FRAME_START1) {
        have_first = true;
      }
    } else if (b == BP1048_FRAME_START2) {
      break;
    } else if (b == BP1048_FRAME_START1) {
      have_first = true;
    } else {
      have_first = false;
    }
  }

  if (!read_one(control, timeout)) {
    return -1;
  }
  uint8_t len;
  if (!read_one(&len, timeout)) {
    return -1;
  }
  if (len > 0) {
    int got = uart_read_bytes(BP1048_UART_NUM, data, len, timeout);
    if (got != (int)len) {
      return -1;
    }
  }
  if (!read_one(&b, timeout)) {
    return -1;
  }
  if (b != BP1048_FRAME_END) {
    return -1;
  }
  return (int)len;
}

/* Only the bounded poll ramp may temporarily write above the final night cap.
 */
static esp_err_t bp1048_write_volume(uint8_t v, bool force) {
  if (!force && v == s_last_vol) {
    return ESP_OK;
  }
  uint8_t data[3] = {BP1048_CTRL_VOLUME, v, 0x00};
  if (send_frame(BP1048_CMD_CONTROL, data, 3) != ESP_OK) {
    return ESP_FAIL;
  }
  uint8_t rsp_ctrl;
  uint8_t rsp[BP1048_BUF_LEN];
  int n = recv_frame(&rsp_ctrl, rsp, pdMS_TO_TICKS(BP1048_ACK_TIMEOUT_MS));
  if (n < 2 || rsp_ctrl != BP1048_CMD_CONTROL || rsp[0] != BP1048_CTRL_VOLUME) {
    ESP_LOGW(TAG, "set_volume(%u) no ack (n=%d)", v, n);
    return ESP_FAIL;
  }
  if (rsp[1] != 0x01) {
    ESP_LOGW(TAG, "set_volume(%u) rejected (status=0x%02x)", v, rsp[1]);
    return ESP_FAIL;
  }
  s_last_vol = v;
  s_volume_command_us = esp_timer_get_time();
  s_polled_vol = v; // avoid echo as external change
  ESP_LOGI(TAG, "volume set %u/32 (%u%%)", v, bp1048_vol_to_percent(v));
  return ESP_OK;
}

static esp_err_t bp1048_set_volume(uint8_t v, bool force) {
  return bp1048_write_volume(night_mode_limit_steps(v, BP1048_VOL_MAX), force);
}

static esp_err_t bp1048_set_mode(uint8_t m) {
  uint8_t data[3] = {BP1048_CTRL_MODE, m, 0x00};
  if (send_frame(BP1048_CMD_CONTROL, data, 3) != ESP_OK) {
    return ESP_FAIL;
  }
  uint8_t rsp_ctrl;
  uint8_t rsp[BP1048_BUF_LEN];
  int n = recv_frame(&rsp_ctrl, rsp, pdMS_TO_TICKS(BP1048_ACK_TIMEOUT_MS));
  if (n < 2 || rsp_ctrl != BP1048_CMD_CONTROL || rsp[0] != BP1048_CTRL_MODE) {
    ESP_LOGW(TAG, "set_mode(%u/%s) no ack (n=%d)", m, mode_name(m), n);
    return ESP_FAIL;
  }
  if (rsp[1] != 0x01) {
    ESP_LOGW(TAG, "set_mode(%u/%s) rejected (status=0x%02x)", m, mode_name(m),
             rsp[1]);
    return ESP_FAIL;
  }
  ESP_LOGI(TAG, "mode set %u (%s)", m, mode_name(m));
  return ESP_OK;
}

static esp_err_t bp1048_read_status(uint8_t *mode, uint8_t *vol, uint8_t *eq) {
  if (send_frame(BP1048_CMD_STATUS, NULL, 0) != ESP_OK) {
    return ESP_FAIL;
  }
  uint8_t rsp_ctrl;
  uint8_t rsp[BP1048_BUF_LEN];
  int n = recv_frame(&rsp_ctrl, rsp, pdMS_TO_TICKS(BP1048_ACK_TIMEOUT_MS));
  if (n < 10 || rsp_ctrl != BP1048_CMD_STATUS) {
    return ESP_FAIL;
  }
  if (mode) {
    *mode = rsp[8];
  }
  if (vol) {
    *vol = rsp[9];
  }
  if (eq) {
    *eq = (n > 12) ? rsp[12] : 0xFF;
  }
  return ESP_OK;
}

static esp_err_t bp1048_get_modes(uint8_t *out, uint8_t *count, uint8_t cap) {
  if (send_frame(BP1048_CMD_MODES, NULL, 0) != ESP_OK) {
    return ESP_FAIL;
  }
  uint8_t rsp_ctrl;
  uint8_t rsp[BP1048_BUF_LEN];
  int n = recv_frame(&rsp_ctrl, rsp, pdMS_TO_TICKS(BP1048_ACK_TIMEOUT_MS));
  if (n < 1 || rsp_ctrl != BP1048_CMD_MODES) {
    return ESP_FAIL;
  }
  uint8_t total = rsp[0];
  uint8_t copy = (total < cap) ? total : cap;
  for (uint8_t i = 0; i < copy; i++) {
    out[i] = rsp[1 + i];
  }
  *count = copy;
  return ESP_OK;
}

static esp_err_t bp1048_media_query(uint8_t type, uint8_t *out, int *out_len) {
  uint8_t q = type;
  if (send_frame(BP1048_CMD_MEDIA, &q, 1) != ESP_OK) {
    if (type == 0) {
      ESP_LOGD(TAG, "media overview send failed");
    } else {
      ESP_LOGW(TAG, "media query type=%u send failed", type);
    }
    return ESP_FAIL;
  }
  uint8_t rsp_ctrl;
  int n = recv_frame(&rsp_ctrl, out, pdMS_TO_TICKS(BP1048_MEDIA_TIMEOUT_MS));
  if (n < 1 || rsp_ctrl != BP1048_CMD_MEDIA || out[0] != type) {
    // Overview is polled often — keep failures at DEBUG to avoid UART spam.
    if (type == 0) {
      ESP_LOGD(TAG, "media overview no/invalid rsp (n=%d ctrl=0x%02x)", n,
               rsp_ctrl);
    } else {
      ESP_LOGW(TAG, "media query type=%u no/invalid rsp (n=%d ctrl=0x%02x)",
               type, n, rsp_ctrl);
    }
    return ESP_FAIL;
  }
  *out_len = n;
  return ESP_OK;
}

/** Fetch EQ profile names via 0xF1 (UTF-8 length-prefixed list). */
static esp_err_t bp1048_fetch_eq_profiles(void) {
  if (send_frame(BP1048_CMD_EQ_LIST, NULL, 0) != ESP_OK) {
    return ESP_FAIL;
  }
  uint8_t rsp_ctrl;
  uint8_t rsp[BP1048_BUF_LEN];
  int n = recv_frame(&rsp_ctrl, rsp, pdMS_TO_TICKS(BP1048_MEDIA_TIMEOUT_MS));
  if (n < 1 || rsp_ctrl != BP1048_CMD_EQ_LIST) {
    ESP_LOGW(TAG, "EQ list no/invalid rsp (n=%d ctrl=0x%02x)", n, rsp_ctrl);
    return ESP_FAIL;
  }
  uint8_t total = rsp[0];
  if (total > BP1048_EQ_MAX) {
    total = BP1048_EQ_MAX;
  }
  memset(s_eq_names, 0, sizeof(s_eq_names));
  int pos = 1;
  uint8_t got = 0;
  while (got < total && pos < n) {
    uint8_t len = rsp[pos++];
    if (len == 0 || pos + len > n) {
      break;
    }
    size_t copy = len;
    if (copy >= BP1048_EQ_NAME_LEN) {
      copy = BP1048_EQ_NAME_LEN - 1;
    }
    memcpy(s_eq_names[got], &rsp[pos], copy);
    s_eq_names[got][copy] = '\0';
    pos += len;
    ESP_LOGI(TAG, "EQ[%u]=%s", got, s_eq_names[got]);
    got++;
  }
  s_eq_count = got;
  ESP_LOGI(TAG, "EQ profiles: %u", s_eq_count);
  return (got > 0) ? ESP_OK : ESP_FAIL;
}

static void notify_eq_overlay(uint8_t eq_idx, bool force) {
  if (eq_idx == 0xFF) {
    return;
  }
  if (!force && eq_idx == s_polled_eq) {
    return;
  }
  s_polled_eq = eq_idx;
  char zh[24];
  char en[BP1048_EQ_NAME_LEN];
  snprintf(zh, sizeof(zh), "音效%u", (unsigned)(eq_idx + 1));
  if (eq_idx < s_eq_count && s_eq_names[eq_idx][0]) {
    strlcpy(en, s_eq_names[eq_idx], sizeof(en));
  } else {
    snprintf(en, sizeof(en), "Effect%u", (unsigned)(eq_idx + 1));
  }
  ESP_LOGI(TAG, "EQ overlay: %s / %s", zh, en);
  display_show_effect(zh, en);
}

/** BP1048 TX → ESP32 RX: idle HIGH when powered; held LOW when off. */
static bool soc_tx_line_high(void) {
  return gpio_get_level((gpio_num_t)CONFIG_BT_SOC_UART_RX_GPIO) != 0;
}

static void run_boot_ui_sequence(void) {
  s_boot_mode_done = false;
  if (bp1048_fetch_eq_profiles() != ESP_OK) {
    ESP_LOGW(TAG, "boot: EQ profile list unavailable");
  }
  {
    uint8_t mode = 0;
    uint8_t vol = 0;
    uint8_t eq = 0xFF;
    if (bp1048_read_status(&mode, &vol, &eq) == ESP_OK) {
      s_polled_mode = mode;
      s_polled_vol = vol;
      notify_eq_overlay(eq, true);
    }
  }
  boot_prefer_mode();
}

/**
 * Probe UART while SoC TX is high.
 * @param powered_off set true if TX dropped low during the window (not fatal).
 * @return true if status read succeeded.
 */
static bool probe_while_tx_high(bool *powered_off) {
  if (powered_off) {
    *powered_off = false;
  }
  if (!soc_tx_line_high()) {
    if (powered_off) {
      *powered_off = true;
    }
    return false;
  }
  int64_t deadline = esp_timer_get_time() + (int64_t)BP1048_PROBE_MS * 1000;
  while (esp_timer_get_time() < deadline) {
    if (!soc_tx_line_high()) {
      if (powered_off) {
        *powered_off = true;
      }
      ESP_LOGW(TAG, "probe: BP1048 TX went low");
      return false;
    }
    uint8_t mode = 0;
    uint8_t vol = 0;
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(BP1048_VOL_MUTEX_MS)) == pdTRUE) {
      esp_err_t err = bp1048_read_status(&mode, &vol, NULL);
      xSemaphoreGive(s_mutex);
      if (err == ESP_OK) {
        s_polled_mode = mode;
        s_polled_vol = vol;
        s_online = true;
        ESP_LOGI(TAG, "SoC online: mode=%u (%s) vol=%u/32 (%u%%)", mode,
                 mode_name(mode), vol, bp1048_vol_to_percent(vol));
        return true;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
  ESP_LOGE(TAG, "SoC TX high but no UART status after %d ms", BP1048_PROBE_MS);
  return false;
}

static void fatal_soc_hang(void) {
  display_show_fatal_error();
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

/** Block until TX is high (power-save while low), then probe; fatal only if
 *  TX stays high but UART never answers. */
static void boot_wait_soc_and_probe(void) {
  for (;;) {
    if (!soc_tx_line_high()) {
      ESP_LOGW(TAG, "boot: BP1048 TX low — waiting for SoC power-on");
      enter_soc_power_off();
      while (!soc_tx_line_high()) {
        vTaskDelay(pdMS_TO_TICKS(BP1048_POLL_OFFLINE_MS));
      }
      ESP_LOGI(TAG, "boot: BP1048 TX high — leaving power-save");
      s_soc_powered = true;
      s_rx_low_since_us = 0;
      system_power_save_leave();
      display_resume_boot_ui();
      vTaskDelay(pdMS_TO_TICKS(200));
    } else {
      s_soc_powered = true;
      s_rx_low_since_us = 0;
    }

    bool powered_off = false;
    if (probe_while_tx_high(&powered_off)) {
      return;
    }
    if (powered_off) {
      continue; // SoC off again — keep waiting, never fatal
    }
    // RX high but status unreachable → 系统异常
    fatal_soc_hang();
  }
}

static void enter_soc_power_off(void) {
  if (!s_soc_powered) {
    return; // already in power-off hold
  }
  ESP_LOGW(TAG, "BP1048 TX held low — treating SoC as powered off");
  s_soc_powered = false;
  s_rx_low_since_us = 0;
  s_online = false;
  end_media_session("SoC power off");
  s_expect_mode = 0xFF;
  s_mode_settle_us = 0;
  display_show_power_off();
  vTaskDelay(pdMS_TO_TICKS(1000));
  display_enter_power_hold();
  system_power_save_enter();
}

static void leave_soc_power_off(void) {
  ESP_LOGI(TAG, "BP1048 TX high — SoC powered on, probing UART");
  s_soc_powered = true;
  s_rx_low_since_us = 0;
  system_power_save_leave();
  display_resume_boot_ui();
  vTaskDelay(pdMS_TO_TICKS(200));

  bool powered_off = false;
  if (probe_while_tx_high(&powered_off)) {
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(BP1048_VOL_MUTEX_MS)) == pdTRUE) {
      run_boot_ui_sequence();
      xSemaphoreGive(s_mutex);
    }
    return;
  }
  if (powered_off) {
    enter_soc_power_off();
    return;
  }
  fatal_soc_hang();
}

/** Sample SoC TX line; enter/leave power-save on sustained LOW / rising HIGH.
 */
static void check_soc_power_line(void) {
  bool high = soc_tx_line_high();
  int64_t now = esp_timer_get_time();
  if (!s_soc_powered) {
    if (high) {
      leave_soc_power_off();
    }
    return;
  }
  if (high) {
    s_rx_low_since_us = 0;
    return;
  }
  if (s_rx_low_since_us == 0) {
    s_rx_low_since_us = now;
    return;
  }
  if ((now - s_rx_low_since_us) >= (int64_t)BP1048_RX_LOW_MS * 1000) {
    enter_soc_power_off();
  }
}

static uint8_t pick_spdif_mode(void) {
  uint8_t modes[16];
  uint8_t count = 0;
  if (bp1048_get_modes(modes, &count, sizeof(modes)) != ESP_OK || count == 0) {
    ESP_LOGW(TAG, "could not read available modes; assuming optical");
    return BP1048_MODE_OPTICAL;
  }
  bool has_optical = false;
  bool has_coaxial = false;
  for (uint8_t i = 0; i < count; i++) {
    if (modes[i] == BP1048_MODE_OPTICAL) {
      has_optical = true;
    } else if (modes[i] == BP1048_MODE_COAXIAL) {
      has_coaxial = true;
    }
  }
  if (has_optical) {
    return BP1048_MODE_OPTICAL;
  }
  if (has_coaxial) {
    return BP1048_MODE_COAXIAL;
  }
  return 0;
}

/* Boot preference: USB sound card > U盘 > AUX > Bluetooth. */
static uint8_t pick_boot_mode(const uint8_t *modes, uint8_t count) {
  static const uint8_t pref[] = {BP1048_MODE_USB_SND, BP1048_MODE_UDISK,
                                 BP1048_MODE_AUX, BP1048_MODE_BT};
  for (unsigned p = 0; p < sizeof(pref); p++) {
    for (uint8_t i = 0; i < count; i++) {
      if (modes[i] == pref[p]) {
        return pref[p];
      }
    }
  }
  return 0;
}

static void save_current_state(uint8_t current_mode, uint8_t current_vol) {
  if (is_spdif_mode(current_mode)) {
    s_have_saved = false;
    ESP_LOGI(TAG, "already in S/PDIF mode %u — nothing to restore later",
             current_mode);
  } else {
    s_saved_mode = current_mode;
    s_saved_vol = current_vol;
    s_have_saved = true;
    ESP_LOGI(TAG, "saved mode %u (%s) vol %u/32 (will restore on disconnect)",
             current_mode, mode_name(current_mode), current_vol);
  }
}

static void note_mode_commanded(uint8_t m) {
  s_polled_mode = m;
  s_expect_mode = m;
  s_mode_settle_us =
      esp_timer_get_time() + (int64_t)BP1048_MODE_SETTLE_MS * 1000;
}

/** Pause AirPlay so the SoC can play from BT/USB/etc. without contention. */
static void pause_airplay_for_yield(void) {
  ESP_LOGI(TAG, "pausing AirPlay (SoC left S/PDIF)");
  if (dacp_is_active()) {
    dacp_send_pause();
  }
  audio_receiver_stop();
  // Drive OLED to paused; HOLD must not reclaim S/PDIF (see on_event).
  playback_events_emit(PLAYBACK_SOURCE_AIRPLAY, PLAYBACK_EVENT_PAUSED, NULL);
}

static void apply_airplay_volume(void) {
  float db = BP1048_VOL_MIN_DB;
  settings_get_volume(&db);
  uint8_t step = apply_mode_volume_protect(db_to_bp1048_vol(db));
  bp1048_set_volume(step, true);
}

static bool switch_to_spdif(void) {
  uint8_t chosen = pick_spdif_mode();
  if (chosen == 0) {
    return false;
  }
  if (bp1048_set_mode(chosen) != ESP_OK) {
    ESP_LOGW(TAG, "failed to switch to S/PDIF mode %u", chosen);
    return false;
  }
  ESP_LOGI(TAG, "switched to S/PDIF mode %u (%s)", chosen,
           chosen == BP1048_MODE_OPTICAL ? "optical" : "coaxial");
  note_mode_commanded(chosen);
  display_show_input_mode(DISPLAY_INPUT_AIRPLAY);
  apply_airplay_volume();
  return true;
}

static void restore_saved_state(void) {
  if (!s_have_saved) {
    return;
  }
  uint8_t m = s_saved_mode;
  uint8_t v = s_saved_vol;
  s_have_saved = false;
  if (bp1048_set_mode(m) != ESP_OK) {
    ESP_LOGW(TAG, "failed to restore mode %u", m);
    return;
  }
  ESP_LOGI(TAG, "restored mode %u (%s)", m, mode_name(m));
  note_mode_commanded(m);
  display_input_mode_t dm = mode_to_display(m);
  if (dm != DISPLAY_INPUT_NONE) {
    display_show_input_mode(dm);
  }
  v = apply_mode_volume_protect(v);
  bp1048_set_volume(v, true);
}

static void emit_volume_percent(uint8_t pct) {
  playback_event_data_t data = {0};
  data.volume.volume_percent = pct;
  emit_local(PLAYBACK_EVENT_VOLUME, &data);
}

static void parse_title_artist(const char *raw, char *title, size_t tlen,
                               char *artist, size_t alen) {
  title[0] = '\0';
  artist[0] = '\0';
  const char *sep = strstr(raw, " - ");
  if (sep && sep != raw) {
    size_t an = (size_t)(sep - raw);
    if (an >= alen) {
      an = alen - 1;
    }
    memcpy(artist, raw, an);
    artist[an] = '\0';
    strlcpy(title, sep + 3, tlen);
  } else {
    strlcpy(title, raw, tlen);
  }
  // Strip common file extensions from title
  size_t tl = strlen(title);
  const char *exts[] = {".FLAC", ".flac", ".MP3", ".mp3", ".WAV",
                        ".wav",  ".AAC",  ".aac", ".M4A", ".m4a"};
  for (unsigned i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
    size_t el = strlen(exts[i]);
    if (tl > el && strcasecmp(title + tl - el, exts[i]) == 0) {
      title[tl - el] = '\0';
      break;
    }
  }
}

static void end_media_session(const char *reason) {
  if (!s_media_session) {
    return;
  }
  ESP_LOGI(TAG, "media session end (%s)", reason ? reason : "?");
  emit_local(PLAYBACK_EVENT_DISCONNECTED, NULL);
  s_media_session = false;
  s_media_playing = false;
  s_title_ver = 0xFF;
  s_album_ver = 0xFF;
  s_last_media_info_us = 0;
}

static void poll_media(bp1048_state_t coex) {
  if (coex == BP1048_SPDIF || coex == BP1048_RESTORE_WAIT) {
    end_media_session("AirPlay/S/PDIF");
    return;
  }
  // Experimental OLED media info off → never poll 0xEB / never leave BT
  // standby.
  if (!s_bt_media_display) {
    end_media_session("BT media display off");
    return;
  }
  // AUX / USB / TF: idle standby labels only — no now-playing chrome.
  if (!is_bt_media_mode(s_polled_mode)) {
    end_media_session(mode_name(s_polled_mode));
    return;
  }

  uint8_t buf[BP1048_BUF_LEN];
  int n = 0;
  if (bp1048_media_query(0, buf, &n) != ESP_OK || n < 3) {
    return;
  }
  bool supported = (n > 1) ? (buf[1] != 0) : false;
  bool playing = (n > 2) ? (buf[2] != 0) : false;
  uint32_t pos = 0;
  uint32_t dur = 0;
  uint8_t title_ver = 0;
  uint8_t album_ver = 0;
  if (n >= 14) {
    pos = (uint32_t)buf[3] | ((uint32_t)buf[4] << 8);
    dur = (uint32_t)buf[5] | ((uint32_t)buf[6] << 8);
    title_ver = buf[12];
    album_ver = buf[13];
  }

  playback_event_data_t meta = {0};
  meta.metadata.duration_secs = dur;
  meta.metadata.position_secs = pos;

  bool want_text = supported || title_ver != 0 || album_ver != 0;
  bool got_new_text = false;
  if (want_text && title_ver != s_title_ver) {
    ESP_LOGI(TAG, "media title_ver %u -> %u — fetching", s_title_ver,
             title_ver);
    uint8_t tbuf[BP1048_BUF_LEN];
    int tn = 0;
    if (bp1048_media_query(2, tbuf, &tn) == ESP_OK) {
      s_title_ver = title_ver;
      if (tn > 1) {
        char utf8[METADATA_STRING_MAX * 2];
        gbk_to_utf8(tbuf + 1, (size_t)(tn - 1), utf8, sizeof(utf8));
        parse_title_artist(utf8, meta.metadata.title,
                           sizeof(meta.metadata.title), meta.metadata.artist,
                           sizeof(meta.metadata.artist));
        ESP_LOGI(TAG, "media title=\"%s\" artist=\"%s\"", meta.metadata.title,
                 meta.metadata.artist);
        got_new_text = meta.metadata.title[0] || meta.metadata.artist[0];
      } else {
        ESP_LOGI(TAG, "media title empty (ver=%u)", title_ver);
      }
    }
  }
  if (want_text && album_ver != s_album_ver) {
    ESP_LOGI(TAG, "media album_ver %u -> %u — fetching", s_album_ver,
             album_ver);
    uint8_t abuf[BP1048_BUF_LEN];
    int an = 0;
    if (bp1048_media_query(3, abuf, &an) == ESP_OK) {
      s_album_ver = album_ver;
      if (an > 1) {
        gbk_to_utf8(abuf + 1, (size_t)(an - 1), meta.metadata.album,
                    sizeof(meta.metadata.album));
        ESP_LOGI(TAG, "media album=\"%s\"", meta.metadata.album);
        if (meta.metadata.album[0]) {
          got_new_text = true;
        }
      } else {
        ESP_LOGI(TAG, "media album empty (ver=%u)", album_ver);
      }
    }
  }

  // "Has media info" = non-empty text this cycle, or cached versions still
  // match (SoC did not clear metadata). After a stretch with no info, drop to
  // standby.
  bool has_info = meta.metadata.title[0] || meta.metadata.artist[0] ||
                  meta.metadata.album[0];
  int64_t now = esp_timer_get_time();
  if (has_info) {
    s_last_media_info_us = now;
  } else if (s_media_session) {
    bool versions_stable =
        (title_ver == s_title_ver && album_ver == s_album_ver) &&
        (s_title_ver != 0xFF || s_album_ver != 0xFF);
    if (versions_stable) {
      has_info = true;
      s_last_media_info_us = now;
    } else if (s_last_media_info_us != 0 &&
               (now - s_last_media_info_us) <
                   (int64_t)BP1048_MEDIA_IDLE_MS * 1000) {
      has_info = true; // brief UART/empty grace
    }
  }

  if (!has_info) {
    if (s_media_session) {
      end_media_session("media info lost");
    }
    return;
  }

  if (!s_media_session) {
    ESP_LOGI(TAG, "media session start (BT) playing=%d", (int)playing);
    s_media_session = true;
    s_media_playing = playing;
    // Skip CONNECTED ("已连接") — BT idle is standby "蓝牙模式"; go straight
    // to now-playing when metadata is present.
    emit_local(playing ? PLAYBACK_EVENT_PLAYING : PLAYBACK_EVENT_PAUSED, NULL);
  } else if (playing != s_media_playing) {
    s_media_playing = playing;
    ESP_LOGI(TAG, "media %s", playing ? "playing" : "paused");
    emit_local(playing ? PLAYBACK_EVENT_PLAYING : PLAYBACK_EVENT_PAUSED, NULL);
  }

  if (got_new_text || meta.metadata.title[0] || meta.metadata.artist[0] ||
      meta.metadata.album[0]) {
    emit_local(PLAYBACK_EVENT_METADATA, &meta);
  }
}

static bp1048_state_t poll_status(bp1048_state_t coex, TickType_t *wake_at) {
  uint8_t mode = 0;
  uint8_t vol = 0;
  uint8_t eq = 0xFF;
  if (bp1048_read_status(&mode, &vol, &eq) != ESP_OK) {
    return coex;
  }
  /* A genuine knob change may release the post-night hold. Ignore our own
   * write echo and the settling interval, then enforce the current ceiling
   * for every local source, even when no mode transition occurred. */
  if (mode == s_polled_mode && s_expect_mode == 0xFF && s_polled_vol != 0xFF &&
      vol != s_polled_vol && vol != s_last_vol &&
      esp_timer_get_time() - s_volume_command_us > 500000)
    night_mode_user_volume_changed();
  bool mode_change =
      mode != s_polled_mode &&
      !(s_expect_mode != 0xFF && esp_timer_get_time() < s_mode_settle_us &&
        mode != s_expect_mode) &&
      !(s_expect_mode != 0xFF && mode == s_expect_mode);
  uint8_t night_capped = dspbox_night_poll_target(
      vol, night_mode_limit_steps(BP1048_VOL_MAX, BP1048_VOL_MAX), mode_change,
      mode_change ? volume_protect_percent() : 100);
  if (s_last_vol != 0xFF && night_capped > s_last_vol &&
      esp_timer_get_time() - s_volume_command_us <= 500000)
    night_capped = s_last_vol; /* delayed status must not reverse our ramp */
  if (night_capped != vol &&
      bp1048_write_volume(night_capped, true) == ESP_OK) {
    vol = night_capped;
    if (s_have_saved && s_saved_vol > vol)
      s_saved_vol = vol;
    emit_volume_percent(bp1048_vol_to_percent(vol));
  }
  if (mode != s_polled_mode) {
    // After we command a mode, the SoC may still report the previous one for
    // a few hundred ms — treating that as a real change flashes AirPlay↔BT.
    if (s_expect_mode != 0xFF && esp_timer_get_time() < s_mode_settle_us &&
        mode != s_expect_mode) {
      ESP_LOGD(TAG, "mode poll %u (%s) ignored (settling to %u/%s)", mode,
               mode_name(mode), s_expect_mode, mode_name(s_expect_mode));
    } else {
      ESP_LOGI(TAG, "mode %u (%s) -> %u (%s)", s_polled_mode,
               mode_name(s_polled_mode), mode, mode_name(mode));
      // True when this poll matches a mode we just commanded (AirPlay S/PDIF,
      // restore, boot prefer). Skip protect here — those paths already apply
      // a capped volume; a lagging SoC status could otherwise re-raise it.
      bool commanded = (s_expect_mode != 0xFF && mode == s_expect_mode);
      s_polled_mode = mode;
      if (mode == s_expect_mode) {
        s_expect_mode = 0xFF;
        s_mode_settle_us = 0;
      }

      // Cap loud levels when the user/SoC changes input.
      if (!commanded) {
        enforce_volume_protect(&vol);
        if (s_have_saved) {
          s_saved_vol = vol;
        }
      }

      // User (or SoC UI) left S/PDIF while AirPlay was driving it — pause
      // AirPlay and let the display follow the new local mode (e.g. BT).
      if ((coex == BP1048_SPDIF || coex == BP1048_RESTORE_WAIT) &&
          !is_spdif_mode(mode)) {
        ESP_LOGI(TAG, "SoC left S/PDIF during AirPlay — yield to %u (%s)", mode,
                 mode_name(mode));
        s_expect_mode = 0xFF;
        s_mode_settle_us = 0;
        if (coex == BP1048_SPDIF) {
          pause_airplay_for_yield();
        }
        s_saved_mode = mode;
        s_saved_vol = vol;
        s_have_saved = true;
        if (wake_at) {
          *wake_at = 0;
        }
        display_input_mode_t dm = mode_to_display(mode);
        if (dm != DISPLAY_INPUT_NONE) {
          display_show_input_mode(dm);
        }
        coex = BP1048_IDLE;
      } else if (coex != BP1048_SPDIF && coex != BP1048_RESTORE_WAIT) {
        // Normal idle: show mode overlay for user/SoC changes.
        display_input_mode_t dm = mode_to_display(mode);
        if (dm != DISPLAY_INPUT_NONE) {
          display_show_input_mode(dm);
        }
      }
    }
  }
  if (vol != s_polled_vol) {
    ESP_LOGI(TAG, "volume polled %u -> %u/32 (%u%%)", s_polled_vol, vol,
             bp1048_vol_to_percent(vol));
    // External (or knob) change — show ring. Skip if we just wrote the same.
    if (vol != s_last_vol || s_polled_vol == 0xFF) {
      emit_volume_percent(bp1048_vol_to_percent(vol));
    }
    s_polled_vol = vol;
  }
  if (eq != 0xFF) {
    notify_eq_overlay(eq, false);
  }
  return coex;
}

static void boot_prefer_mode(void) {
  if (s_boot_mode_done) {
    return;
  }
  s_boot_mode_done = true;
  uint8_t modes[16];
  uint8_t count = 0;
  if (bp1048_get_modes(modes, &count, sizeof(modes)) != ESP_OK || count == 0) {
    ESP_LOGW(TAG, "boot: no modes list");
    return;
  }
  ESP_LOGI(TAG, "boot: %u modes available", count);
  for (uint8_t i = 0; i < count; i++) {
    ESP_LOGI(TAG, "boot:   mode[%u]=%u (%s)", i, modes[i], mode_name(modes[i]));
  }
  uint8_t want = pick_boot_mode(modes, count);
  if (want == 0) {
    ESP_LOGI(TAG, "boot: no preferred mode among available");
    return;
  }
  uint8_t cur = 0;
  uint8_t vol = 0;
  if (bp1048_read_status(&cur, &vol, NULL) == ESP_OK && cur == want) {
    s_polled_mode = cur;
    s_polled_vol = vol;
    ESP_LOGI(TAG, "boot: already in preferred mode %u", want);
    enforce_volume_protect(&vol);
  } else if (bp1048_set_mode(want) == ESP_OK) {
    ESP_LOGI(TAG, "boot: switched to preferred mode %u", want);
    note_mode_commanded(want);
    s_polled_mode = want;
    if (bp1048_read_status(&cur, &vol, NULL) == ESP_OK) {
      enforce_volume_protect(&vol);
    }
  } else {
    return;
  }
  display_input_mode_t dm = mode_to_display(want);
  if (dm != DISPLAY_INPUT_NONE) {
    display_show_input_mode(dm);
  }
}

static bp1048_state_t on_event(bp1048_state_t state, bp1048_event_t evt,
                               TickType_t *wake_at) {
  switch (evt) {
  case BP1048_EVT_ACTIVE:
    // Playing / connected: cancel pending BT restore and ensure S/PDIF.
    // Also reclaims optical after the user manually left S/PDIF for BT.
    if (state == BP1048_RESTORE_WAIT) {
      ESP_LOGI(TAG, "AirPlay active — cancelling pending restore to BT");
      *wake_at = 0;
      xSemaphoreTake(s_mutex, portMAX_DELAY);
      {
        uint8_t mode = 0;
        uint8_t vol = 0;
        if (bp1048_read_status(&mode, &vol, NULL) == ESP_OK &&
            !is_spdif_mode(mode)) {
          ESP_LOGW(TAG, "AirPlay active but SoC mode=%u (%s); forcing S/PDIF",
                   mode, mode_name(mode));
          switch_to_spdif();
        } else {
          if (is_spdif_mode(mode)) {
            note_mode_commanded(mode);
          }
          apply_airplay_volume();
        }
      }
      xSemaphoreGive(s_mutex);
      return BP1048_SPDIF;
    }
    if (state == BP1048_SPDIF) {
      return BP1048_SPDIF;
    }
    // IDLE (yielded to BT, or restore already done): switch to S/PDIF now.
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    {
      uint8_t mode = 0;
      uint8_t vol = 0;
      if (bp1048_read_status(&mode, &vol, NULL) == ESP_OK) {
        ESP_LOGI(TAG, "AirPlay active — SoC mode=%u (%s) vol=%u/32", mode,
                 mode_name(mode), vol);
        save_current_state(mode, vol);
        if (is_spdif_mode(mode)) {
          note_mode_commanded(mode);
          apply_airplay_volume();
          display_show_input_mode(DISPLAY_INPUT_AIRPLAY);
        } else {
          switch_to_spdif();
        }
      } else {
        ESP_LOGW(TAG, "AirPlay active — SoC status unreadable; attempting "
                      "switch");
        switch_to_spdif();
      }
    }
    xSemaphoreGive(s_mutex);
    return BP1048_SPDIF;

  case BP1048_EVT_HOLD:
    // Paused: keep a live session from restoring to BT, but do not reclaim
    // S/PDIF if we already yielded to a manual BT/USB/AUX mode.
    if (state == BP1048_RESTORE_WAIT) {
      ESP_LOGI(TAG, "AirPlay paused — cancelling pending restore to BT");
      *wake_at = 0;
      return BP1048_SPDIF;
    }
    return state;

  case BP1048_EVT_DISCONNECTED:
    if ((state == BP1048_SPDIF || state == BP1048_RESTORE_WAIT) &&
        s_have_saved) {
      *wake_at = xTaskGetTickCount() + pdMS_TO_TICKS(BP1048_RESTORE_IDLE_MS);
      ESP_LOGI(TAG, "AirPlay disconnected — restore in %u ms",
               BP1048_RESTORE_IDLE_MS);
      return BP1048_RESTORE_WAIT;
    }
    if (state == BP1048_SPDIF || state == BP1048_RESTORE_WAIT) {
      ESP_LOGI(TAG, "AirPlay disconnected — no saved mode to restore");
    }
    *wake_at = 0;
    return BP1048_IDLE;
  }
  return state;
}

static bp1048_state_t on_timeout(bp1048_state_t state) {
  if (state != BP1048_RESTORE_WAIT) {
    return state;
  }
  ESP_LOGI(TAG, "AirPlay idle elapsed — restoring SoC mode");
  xSemaphoreTake(s_mutex, portMAX_DELAY);
  restore_saved_state();
  xSemaphoreGive(s_mutex);
  return BP1048_IDLE;
}

static void bp1048_task(void *arg) {
  (void)arg;
  bp1048_state_t state = BP1048_IDLE;
  TickType_t wake_at = 0;

  // Wait for SoC power (TX high), then UART probe. Fatal only if TX is high
  // but status never answers.
  boot_wait_soc_and_probe();

  xSemaphoreTake(s_mutex, portMAX_DELAY);
  run_boot_ui_sequence();
  xSemaphoreGive(s_mutex);

  TickType_t last_status = xTaskGetTickCount();
  TickType_t last_media = last_status;

  for (;;) {
    // Prefer GPIO sense over UART when deciding power state.
    check_soc_power_line();

    TickType_t now = xTaskGetTickCount();
    TickType_t poll_ms =
        s_soc_powered ? BP1048_POLL_STATUS_MS : BP1048_POLL_OFFLINE_MS;
    TickType_t timeout = pdMS_TO_TICKS(poll_ms);
    if (s_soc_powered && state == BP1048_RESTORE_WAIT) {
      int32_t remaining = (int32_t)(wake_at - now);
      if (remaining < (int32_t)timeout) {
        timeout = (remaining > 0) ? (TickType_t)remaining : 0;
      }
    }

    bp1048_event_t evt;
    if (xQueueReceive(s_queue, &evt, timeout) == pdTRUE) {
      if (s_soc_powered) {
        state = on_event(state, evt, &wake_at);
      }
    } else if (s_soc_powered && state == BP1048_RESTORE_WAIT &&
               (int32_t)(wake_at - xTaskGetTickCount()) <= 0) {
      state = on_timeout(state);
    }

    if (!s_soc_powered) {
      continue; // 1 Hz GPIO sense only — no UART traffic
    }

    now = xTaskGetTickCount();
    bool do_status =
        (now - last_status) >= pdMS_TO_TICKS(BP1048_POLL_STATUS_MS);
    bool do_media = (now - last_media) >= pdMS_TO_TICKS(BP1048_POLL_MEDIA_MS);
    if (do_status || do_media) {
      if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(BP1048_VOL_MUTEX_MS)) ==
          pdTRUE) {
        if (do_status) {
          last_status = now;
          state = poll_status(state, &wake_at);
        }
        if (do_media) {
          last_media = now;
          poll_media(state);
        }
        xSemaphoreGive(s_mutex);
      }
    }
  }
}

static void bp1048_coex_post(bp1048_event_t event) {
  if (!s_queue) {
    return;
  }
  if (xQueueSend(s_queue, &event, 0) != pdTRUE) {
    ESP_LOGW(TAG, "queue full, dropped event %d", (int)event);
  }
}

static void on_airplay_bp1048_event(playback_source_t source,
                                    playback_event_t event,
                                    const playback_event_data_t *data,
                                    void *user_data) {
  (void)data;
  (void)user_data;
  if (source != PLAYBACK_SOURCE_AIRPLAY) {
    return;
  }
  // PLAYING/CONNECTED reclaim S/PDIF (including after a manual BT yield).
  // PAUSED only cancels a pending restore — it must not yank the SoC back
  // to optical while the user is on BT.
  if (event == PLAYBACK_EVENT_CONNECTED || event == PLAYBACK_EVENT_PLAYING) {
    bp1048_coex_post(BP1048_EVT_ACTIVE);
  } else if (event == PLAYBACK_EVENT_PAUSED) {
    bp1048_coex_post(BP1048_EVT_HOLD);
  } else if (event == PLAYBACK_EVENT_DISCONNECTED) {
    bp1048_coex_post(BP1048_EVT_DISCONNECTED);
  }
}

static void bp1048_dac_set_volume(float volume_db) {
  uint8_t v = db_to_bp1048_vol(volume_db);
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(BP1048_VOL_MUTEX_MS)) != pdTRUE) {
    ESP_LOGW(TAG, "volume %u skipped: UART busy", v);
    return;
  }
  bp1048_set_volume(v, false);
  xSemaphoreGive(s_mutex);
  // AirPlay path already emits PLAYBACK_EVENT_VOLUME from rtsp_conn; no
  // duplicate.
}

static const dac_ops_t s_bp1048_ops = {
    .set_volume = bp1048_dac_set_volume,
};

esp_err_t bt_soc_uart_init(void) {
  if (s_mutex) {
    return ESP_OK;
  }

  uart_config_t uart_cfg = {
      .baud_rate = BP1048_UART_BAUD,
      .data_bits = UART_DATA_8_BITS,
      .parity = UART_PARITY_DISABLE,
      .stop_bits = UART_STOP_BITS_1,
      .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
      .source_clk = UART_SCLK_DEFAULT,
  };
  esp_err_t err = uart_param_config(BP1048_UART_NUM, &uart_cfg);
  if (err != ESP_OK) {
    return err;
  }
  err = uart_set_pin(BP1048_UART_NUM, CONFIG_BT_SOC_UART_TX_GPIO,
                     CONFIG_BT_SOC_UART_RX_GPIO, UART_PIN_NO_CHANGE,
                     UART_PIN_NO_CHANGE);
  if (err != ESP_OK) {
    return err;
  }
  err = uart_driver_install(BP1048_UART_NUM, BP1048_RX_BUF_LEN, 0, 0, NULL, 0);
  if (err != ESP_OK) {
    return err;
  }

  s_mutex = xSemaphoreCreateMutex();
  if (!s_mutex) {
    return ESP_ERR_NO_MEM;
  }
  s_queue = xQueueCreate(BP1048_QUEUE_LEN, sizeof(bp1048_event_t));
  if (!s_queue) {
    vSemaphoreDelete(s_mutex);
    s_mutex = NULL;
    return ESP_ERR_NO_MEM;
  }

  BaseType_t ok = task_create_spiram(bp1048_task, "bp1048", BP1048_TASK_STACK,
                                     NULL, BP1048_TASK_PRIO, &s_task, NULL);
  if (ok != pdPASS) {
    vQueueDelete(s_queue);
    s_queue = NULL;
    vSemaphoreDelete(s_mutex);
    s_mutex = NULL;
    return ESP_ERR_NO_MEM;
  }

  dac_register(&s_bp1048_ops);
  playback_events_register_per_source(on_airplay_bp1048_event, NULL);

  bool media_ui = false;
  if (settings_get_bt_media_display(&media_ui) == ESP_OK) {
    s_bt_media_display = media_ui;
  } else {
    s_bt_media_display = false; // default off
  }
  ESP_LOGI(TAG, "BT media OLED display: %s",
           s_bt_media_display ? "on (experimental)" : "off");

  ESP_LOGI(TAG, "BP1048 UART ready: tx=%d rx=%d %u baud",
           CONFIG_BT_SOC_UART_TX_GPIO, CONFIG_BT_SOC_UART_RX_GPIO,
           BP1048_UART_BAUD);
  return ESP_OK;
}

void bt_soc_set_bt_media_display(bool enabled) {
  if (!s_mutex) {
    s_bt_media_display = enabled;
    return;
  }
  if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(BP1048_VOL_MUTEX_MS)) != pdTRUE) {
    s_bt_media_display = enabled;
    return;
  }
  s_bt_media_display = enabled;
  if (!enabled) {
    end_media_session("BT media display disabled");
  }
  xSemaphoreGive(s_mutex);
  ESP_LOGI(TAG, "BT media OLED display → %s", enabled ? "on" : "off");
}

bool bt_soc_get_bt_media_display(void) {
  return s_bt_media_display;
}
