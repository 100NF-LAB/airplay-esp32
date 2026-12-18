#include "display.h"
#include "playback_events.h"

#include "u8g2.h"
#include "u8g2_esp32_hal.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "settings.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

// Metadata fonts. With CONFIG_DISPLAY_CJK_FONT the title/artist/album lines
// use the WenQuanYi 13px GB2312 font (~220 KB flash) so Chinese and other
// GB2312 characters render; ASCII still draws via its Latin glyphs, so titles
// are no longer bold. Characters outside GB2312 are skipped. Only the u8g2
// OLED backend honors this; the ST7789/LVGL path uses its own fonts.
#if defined(CONFIG_DISPLAY_CJK_FONT)
#define DISPLAY_TITLE_FONT u8g2_font_wqy13_t_gb2312
#define DISPLAY_META_FONT  u8g2_font_wqy13_t_gb2312
#else
#define DISPLAY_TITLE_FONT u8g2_font_7x14B_tf
#define DISPLAY_META_FONT  u8g2_font_6x13_tf
#endif

static const char *TAG = "display";

// ============================================================================
// Display state (protected by copy-on-event, read by render task)
// ============================================================================

typedef enum {
  DISPLAY_STATE_SPLASH,
  DISPLAY_STATE_STANDBY,
  DISPLAY_STATE_CONNECTED,
  DISPLAY_STATE_PLAYING,
  DISPLAY_STATE_PAUSED,
  DISPLAY_STATE_FATAL,
} display_state_t;

#if defined(CONFIG_DISPLAY_SPLASH) && defined(DISPLAY_SPLASH_EMBEDDED)
extern const uint8_t splash_bits[];
extern const unsigned int splash_width;
extern const unsigned int splash_height;
#endif

#if defined(DISPLAY_MODE_ICON_BT)
extern const uint8_t mode_bt_bits[];
extern const unsigned int mode_bt_width;
extern const unsigned int mode_bt_height;
#endif
#if defined(DISPLAY_MODE_ICON_AIRPLAY)
extern const uint8_t mode_airplay_bits[];
extern const unsigned int mode_airplay_width;
extern const unsigned int mode_airplay_height;
#endif
#if defined(DISPLAY_MODE_ICON_USB)
extern const uint8_t mode_usb_bits[];
extern const unsigned int mode_usb_width;
extern const unsigned int mode_usb_height;
#endif
#if defined(DISPLAY_MODE_ICON_AUX)
extern const uint8_t mode_aux_bits[];
extern const unsigned int mode_aux_width;
extern const unsigned int mode_aux_height;
#endif

static u8g2_t s_u8g2;

static struct {
  char title[METADATA_STRING_MAX];
  char artist[METADATA_STRING_MAX];
  char album[METADATA_STRING_MAX];
  uint32_t duration_secs;
  uint32_t position_secs;
  display_state_t state;
  bool dirty;             // set by event callback, cleared by render
  int64_t sync_time_us;   // esp_timer_get_time() when position was last synced
  uint8_t volume_percent; // last reported volume (0..100)
  int64_t volume_change_us; // time of last volume event; 0 = none recently
  int64_t last_activity_us; // time of last state change/volume event; 0 = none
} s_display;

// Set by the renderer (true iff the last render drew the volume overlay) so
// the task can force one clearing render after the 1 s window expires.
static bool s_vol_overlay_drawn = false;
// Volume ring animation: continuous value (0..100) chased toward the latest
// target. New volume events retarget from the current animated position — the
// segment clock restarts, but the ring never jumps or cancels mid-flight.
static float s_vol_anim_from = 0.f;
static float s_vol_anim_to = 0.f;
static int64_t s_vol_anim_start_us = 0;
static bool s_vol_anim_inited = false;

// Full-screen page push between base / mode / volume overlays.
typedef enum { PAGE_BASE = 0, PAGE_MODE, PAGE_VOL } page_kind_t;
// Left:  new enters from left, old exits to the right.
// Right: new enters from right, old exits to the left.
typedef enum { SLIDE_LEFT = 0, SLIDE_RIGHT } slide_dir_t;
static page_kind_t s_page_showing = PAGE_BASE;
static display_input_mode_t s_page_mode = DISPLAY_INPUT_NONE;
// Direction used to push onto the current non-base page; dismiss reverses it.
static slide_dir_t s_page_push_dir = SLIDE_LEFT;
static struct {
  bool active;
  slide_dir_t dir;
  page_kind_t from;
  page_kind_t to;
  display_input_mode_t from_mode;
  display_input_mode_t to_mode;
  int64_t start_us;
} s_slide;

// Woken by xTaskNotifyGive() from the volume event handler so an overlay
// appears promptly even while the task is sleeping in the 1 s play-state
// cadence.
static TaskHandle_t s_display_task = NULL;
// True iff the OLED is in power-save (display off) after the idle timeout.
static bool s_display_blank = false;
// Forced blank while BP1048 SoC is powered off (ignore idle / WiFi wakeups).
static bool s_power_hold = false;
// Full-screen power-off message before entering hold.
static bool s_power_off_msg = false;
static int64_t s_power_off_msg_us = 0;
// OLED sleep timeout in seconds: -1 = Never, 0 = blank immediately, else the
// timeout. Loaded from NVS in display_init(); updated by
// OLED sleep timeouts, hot-reloaded from NVS / WebUI via
// display_set_*_sleep_timeout_s(). Encoding: -1=Never, 0=immediate, else
// seconds.
#define DISPLAY_SLEEP_STANDBY_DEFAULT_S 15
#define DISPLAY_SLEEP_PLAYING_DEFAULT_S (-1) // Never
static int32_t s_sleep_standby_s = DISPLAY_SLEEP_STANDBY_DEFAULT_S;
static int32_t s_sleep_playing_s = DISPLAY_SLEEP_PLAYING_DEFAULT_S;
// UI language code: "zh" or "en". Loaded from NVS in display_init(); updated
// by display_set_language() (WebUI). Stored only — the current renderer does
// not yet depend on it (reserved for the future bilingual OLED renderer).
#define DISPLAY_LANG_DEFAULT "zh"
static char s_language[3] = DISPLAY_LANG_DEFAULT;

// Boot/standby screen: WiFi status pushed by the wifi layer (so the display
// can show connecting/connected/configure without depending on the wifi
// component) and the firmware version pushed from main (which owns the
// FIRMWARE_VERSION compile def — the display component doesn't see it).
// s_wifi_state defaults to CONNECTING; wifi_init_apsta corrects it to CONFIG
// within milliseconds of boot if there are no saved credentials.
static display_wifi_state_t s_wifi_state = DISPLAY_WIFI_CONNECTING;
static char s_wifi_info[40] = {0}; // SSID: STA (connected/connecting) or AP
static char s_wifi_ip[16] = {
    0}; // current STA IP, shown bottom-right of standby
static char s_firmware_ver[16] = {0};
static display_title_mode_t s_title_mode = DISPLAY_TITLE_MODEL;
static int64_t s_splash_end_us = 0; // 0 = no splash active
// Session UI queued while splash is showing (must not end splash early).
static display_state_t s_post_splash_state = DISPLAY_STATE_STANDBY;
// Mode overlay requested during splash — started when splash finishes.
static display_input_mode_t s_deferred_mode = DISPLAY_INPUT_NONE;
static display_input_mode_t s_mode_overlay = DISPLAY_INPUT_NONE;
static int64_t s_mode_overlay_us = 0;
// Sound-effect overlay (after splash at boot, or when EQ profile changes).
static bool s_effect_overlay = false;
static int64_t s_effect_overlay_us = 0;
static char s_effect_zh[24] = {0};
static char s_effect_en[40] = {0};
static bool s_deferred_effect = false;
static char s_deferred_effect_zh[24] = {0};
static char s_deferred_effect_en[40] = {0};
// Mode to show after the effect overlay (boot: splash → effect → mode).
static display_input_mode_t s_mode_after_effect = DISPLAY_INPUT_NONE;
// Last selected input (persists after the mode overlay fades). Used so AirPlay
// standby shows "waiting for connection" instead of WiFi "connected".
static display_input_mode_t s_current_input = DISPLAY_INPUT_NONE;

// Scroll configuration
#define SCROLL_PX_PER_TICK 2
#define SCROLL_GAP_PX      30   // pixel gap before text wraps
#define SCROLL_PAUSE_TICKS 3    // pause before scrolling restarts
#define SCROLL_INTERVAL_MS 33   // ~30 Hz while marquee text is moving
#define PAUSE_INDICATOR_W  14   // reserved width for "||" + gap
#define VOL_INDICATOR_W    22   // reserved width for "100%" + gap
#define VOL_OVERLAY_MS     1500 // full-screen volume ring linger
#define VOL_ANIM_MS        140  // retargetable ease-out segment length
#define VOL_ANIM_POLL_MS   16   // ~60 Hz while the volume ring is visible
#define PAGE_SLIDE_MS      280  // overlay page push (2× volume ring segment)
#define MODE_OVERLAY_MS    1500 // input-mode icon/text linger
#define EFFECT_OVERLAY_MS  1500 // sound-effect name linger
#define POWER_OFF_MSG_MS   1000 // “已关机” / POWER OFF linger
#define OVERLAY_POLL_MS    50   // mode-icon redraw cadence

#if defined(CONFIG_DISPLAY_HEIGHT_32)
#define NUM_SCROLL_LINES 1
#else
#define NUM_SCROLL_LINES 3
#endif

static struct {
  int offset[NUM_SCROLL_LINES];
  int pause_ticks[NUM_SCROLL_LINES];
  bool active; // true if any line is scrolling
} s_scroll;

static void scroll_reset(void) {
  memset(&s_scroll, 0, sizeof(s_scroll));
}

static void scroll_restart(void) {
  for (int i = 0; i < NUM_SCROLL_LINES; i++) {
    s_scroll.offset[i] = 0;
    s_scroll.pause_ticks[i] = SCROLL_PAUSE_TICKS;
  }
}

// ============================================================================
// Helpers
// ============================================================================

/**
 * Draw a separator bar in the gap between wrapped copies of the text.
 */
static void draw_scroll_separator(u8g2_t *u8g2, int x, int y) {
  int ascent = u8g2_GetAscent(u8g2);
  int h = ascent;
  u8g2_DrawVLine(u8g2, x, y - h + 1, h);
}

/**
 * Draw a text line with continuous horizontal scrolling when content exceeds
 * max_w.  The text wraps seamlessly: a vertical bar separator and the text's
 * beginning scroll in from the right before the end scrolls off the left,
 * creating a smooth loop with no snap-back.
 */
static void draw_scrolling_line(u8g2_t *u8g2, int idx, int y, const char *str,
                                int max_w) {
  if (!str || !str[0]) {
    return;
  }

  int text_w = u8g2_GetUTF8Width(u8g2, str);

  if (text_w <= max_w) {
    u8g2_DrawUTF8(u8g2, 0, y, str);
    s_scroll.offset[idx] = 0;
    return;
  }

  // Total loop length: text + gap (the gap holds the separator bar)
  int loop_w = text_w + SCROLL_GAP_PX;

  s_scroll.active = true;
  int ascent = u8g2_GetAscent(u8g2);
  int descent = u8g2_GetDescent(u8g2);
  // CJK (wqy13) ink often sits 1–2px above the nominal ascent. Clip is signed
  // before cast: u8g2_uint_t args would wrap a negative y0 and blank the line.
  int clip_y0 = y - ascent - 2;
  if (clip_y0 < 0) {
    clip_y0 = 0;
  }
  int clip_y1 = y - descent + 2;
  if (clip_y1 <= clip_y0) {
    clip_y1 = clip_y0 + 1;
  }
  u8g2_SetClipWindow(u8g2, 0, (u8g2_uint_t)clip_y0, (u8g2_uint_t)max_w,
                     (u8g2_uint_t)clip_y1);

  int off = s_scroll.offset[idx];

  // Draw the primary copy
  u8g2_DrawUTF8(u8g2, -off, y, str);
  // Draw separator bar in the gap
  draw_scroll_separator(u8g2, text_w + SCROLL_GAP_PX / 2 - off, y);
  // Draw the wrapped copy (appears from the right)
  u8g2_DrawUTF8(u8g2, loop_w - off, y, str);

  u8g2_SetMaxClipWindow(u8g2);

  if (s_scroll.pause_ticks[idx] > 0) {
    s_scroll.pause_ticks[idx]--;
  } else {
    s_scroll.offset[idx] += SCROLL_PX_PER_TICK;
    if (s_scroll.offset[idx] >= loop_w) {
      s_scroll.offset[idx] = 0;
    }
  }
}

/**
 * Draw the progress bar: [====>          ] with time on each side.
 */
/**
 * Get the estimated playback position based on wall-clock interpolation.
 */
static uint32_t get_estimated_position(void) {
  uint32_t pos = s_display.position_secs;
  if (s_display.state == DISPLAY_STATE_PLAYING && s_display.sync_time_us > 0) {
    int64_t elapsed_us = esp_timer_get_time() - s_display.sync_time_us;
    uint32_t elapsed_secs = (uint32_t)(elapsed_us / 1000000);
    pos += elapsed_secs;
    if (s_display.duration_secs > 0 && pos > s_display.duration_secs) {
      pos = s_display.duration_secs;
    }
  }
  return pos;
}

static void draw_progress(u8g2_t *u8g2, int y, uint32_t pos, uint32_t dur) {
  char pos_str[8], dur_str[8];
  playback_format_time_mmss(pos, pos_str, sizeof(pos_str));
  playback_format_time_mmss(dur, dur_str, sizeof(dur_str));

  // Measure time string widths
  int pos_w = u8g2_GetUTF8Width(u8g2, pos_str);
  int dur_w = u8g2_GetUTF8Width(u8g2, dur_str);

  // Draw position time on the left
  u8g2_DrawUTF8(u8g2, 0, y, pos_str);
  // Draw duration time on the right
  u8g2_DrawUTF8(u8g2, 128 - dur_w, y, dur_str);

  // Progress bar between the time strings
  int bar_x = pos_w + 3;
  int bar_w = 128 - dur_w - 3 - bar_x;
  int bar_y = y - 5; // bar height ~5px, top-aligned to text baseline
  int bar_h = 5;

  if (bar_w > 0) {
    // Outline
    u8g2_DrawFrame(u8g2, bar_x, bar_y, bar_w, bar_h);
    // Fill proportional to position
    if (dur > 0 && pos <= dur) {
      int fill = (int)((uint64_t)(bar_w - 2) * pos / dur);
      if (fill > 0) {
        u8g2_DrawBox(u8g2, bar_x + 1, bar_y + 1, fill, bar_h - 2);
      }
    }
  }
}

/**
 * Compose the localized status label for the standby screen (no SSID — that
 * belongs on the bottom bar). Chinese only when the CJK font is compiled in.
 *
 * After WiFi is up, the middle line reflects the current input source so AUX /
 * USB / BT / AirPlay idle screens are distinct from a generic WiFi "connected".
 */
static void build_standby_status(char *buf, size_t len) {
  bool zh = (s_language[0] == 'z');
#if !defined(CONFIG_DISPLAY_CJK_FONT)
  zh = false;
#endif
  switch (s_wifi_state) {
  case DISPLAY_WIFI_CONNECTING:
    strlcpy(buf, zh ? "连接中" : "Connecting", len);
    break;
  case DISPLAY_WIFI_CONFIG:
    strlcpy(buf, zh ? "等待配网" : "Setup", len);
    break;
  case DISPLAY_WIFI_CONNECTED:
  default:
    switch (s_current_input) {
    case DISPLAY_INPUT_AIRPLAY:
      strlcpy(buf, zh ? "等待连接" : "Waiting", len);
      break;
    case DISPLAY_INPUT_BT:
      strlcpy(buf, zh ? "蓝牙模式" : "Bluetooth", len);
      break;
    case DISPLAY_INPUT_AUX:
      strlcpy(buf, zh ? "线路输入" : "LINE IN", len);
      break;
    case DISPLAY_INPUT_USB:
      strlcpy(buf, zh ? "USB输入" : "USB", len);
      break;
    default:
      strlcpy(buf, zh ? "已连接" : "Connected", len);
      break;
    }
    break;
  }
}

static void build_session_connected_status(char *buf, size_t len) {
  bool zh = (s_language[0] == 'z');
#if !defined(CONFIG_DISPLAY_CJK_FONT)
  zh = false;
#endif
  strlcpy(buf, zh ? "已连接" : "Connected", len);
}

/**
 * Fit @a src into @a max_w pixels, appending "..." when truncated. Writes into
 * @a out. Uses the currently selected u8g2 font for width measurement.
 */
static void fit_text_width(u8g2_t *u8g2, char *out, size_t out_len,
                           const char *src, int max_w) {
  if (!out || out_len == 0) {
    return;
  }
  out[0] = '\0';
  if (!src || !src[0] || max_w <= 0) {
    return;
  }
  if (u8g2_GetUTF8Width(u8g2, src) <= max_w) {
    strlcpy(out, src, out_len);
    return;
  }
  const char *ellipsis = "...";
  int ell_w = u8g2_GetUTF8Width(u8g2, ellipsis);
  if (ell_w > max_w) {
    // Not enough room for ellipsis — copy what fits char-by-char.
    size_t n = 0;
    while (src[n] && n + 1 < out_len) {
      out[n] = src[n];
      out[n + 1] = '\0';
      if (u8g2_GetUTF8Width(u8g2, out) > max_w) {
        out[n] = '\0';
        break;
      }
      n++;
    }
    return;
  }
  int budget = max_w - ell_w;
  size_t n = 0;
  while (src[n] && n + 1 < out_len) {
    // Advance one UTF-8 codepoint so we don't split multi-byte chars.
    size_t cp = 1;
    unsigned char c = (unsigned char)src[n];
    if ((c & 0x80) == 0) {
      cp = 1;
    } else if ((c & 0xE0) == 0xC0) {
      cp = 2;
    } else if ((c & 0xF0) == 0xE0) {
      cp = 3;
    } else if ((c & 0xF8) == 0xF0) {
      cp = 4;
    }
    if (n + cp + strlen(ellipsis) >= out_len) {
      break;
    }
    memcpy(out + n, src + n, cp);
    out[n + cp] = '\0';
    if (u8g2_GetUTF8Width(u8g2, out) > budget) {
      out[n] = '\0';
      break;
    }
    n += cp;
  }
  strlcat(out, ellipsis, out_len);
}

/** Draw a centered UTF-8 string, truncating with "..." if wider than disp_w. */
static void draw_centered_fit(u8g2_t *u8g2, int baseline_y, const char *src,
                              int disp_w) {
  char buf[96];
  fit_text_width(u8g2, buf, sizeof(buf), src, disp_w);
  if (!buf[0]) {
    return;
  }
  int w = u8g2_GetUTF8Width(u8g2, buf);
  int x = (disp_w - w) / 2;
  if (x < 0) {
    x = 0;
  }
  u8g2_DrawUTF8(u8g2, x, baseline_y, buf);
}

/**
 * Standby bottom bar: WiFi name left, IP right, at least 16px gap. Truncate
 * the WiFi name (right side) when the gap would otherwise shrink below 16px.
 */
static void draw_standby_bottom_bar(u8g2_t *u8g2, int disp_w, int baseline_y) {
  u8g2_SetFont(u8g2, u8g2_font_helvR08_tf);
  int ip_w = s_wifi_ip[0] ? u8g2_GetUTF8Width(u8g2, s_wifi_ip) : 0;
  const int min_gap = 16;
  int wifi_max = disp_w;
  if (ip_w > 0) {
    wifi_max = disp_w - ip_w - min_gap;
    if (wifi_max < 0) {
      wifi_max = 0;
    }
  }
  char wifi_fit[48];
  fit_text_width(u8g2, wifi_fit, sizeof(wifi_fit), s_wifi_info, wifi_max);
  if (wifi_fit[0]) {
    u8g2_DrawUTF8(u8g2, 0, baseline_y, wifi_fit);
  }
  if (s_wifi_ip[0]) {
    u8g2_DrawUTF8(u8g2, disp_w - ip_w, baseline_y, s_wifi_ip);
  }
}

static void resolve_standby_title(char *buf, size_t len) {
  if (s_title_mode == DISPLAY_TITLE_DEVICE) {
    if (settings_get_device_name(buf, len) == ESP_OK && buf[0]) {
      return;
    }
  }
  strlcpy(buf, CONFIG_DEVICE_MODEL_DISP, len);
}

/** Draw standby chrome (title / status / bottom bar) with @a status text. */
static void draw_standby_layout(int disp_w, const char *status) {
  s_scroll.active = false;
#if defined(CONFIG_DISPLAY_HEIGHT_32)
  char title32[64];
  resolve_standby_title(title32, sizeof(title32));
  u8g2_SetFont(&s_u8g2, u8g2_font_7x14_tf);
  draw_centered_fit(&s_u8g2, 12, title32, disp_w);
#if defined(CONFIG_DISPLAY_CJK_FONT)
  u8g2_SetFont(&s_u8g2, (s_language[0] == 'z') ? u8g2_font_wqy13_t_gb2312
                                               : u8g2_font_6x12_tf);
#else
  u8g2_SetFont(&s_u8g2, u8g2_font_6x12_tf);
#endif
  draw_centered_fit(&s_u8g2, 28, status, disp_w);
#else
  char title[64];
  resolve_standby_title(title, sizeof(title));
  u8g2_SetFont(&s_u8g2, u8g2_font_t0_16b_tf);
  draw_centered_fit(&s_u8g2, 15, title, disp_w);

  bool zh_status = (s_language[0] == 'z');
#if !defined(CONFIG_DISPLAY_CJK_FONT)
  zh_status = false;
#endif
  if (zh_status) {
    u8g2_SetFont(&s_u8g2, u8g2_font_wqy13_t_gb2312);
    draw_centered_fit(&s_u8g2, 22 + 13, status, disp_w);
  } else {
    u8g2_SetFont(&s_u8g2, u8g2_font_t0_16b_tf);
    draw_centered_fit(&s_u8g2, 22 + 15, status, disp_w);
  }

  u8g2_DrawHLine(&s_u8g2, 0, 44, disp_w);
  draw_standby_bottom_bar(&s_u8g2, disp_w, 61);
#endif
}

// ============================================================================
// Rendering
// ============================================================================

// True when the OLED should be powered off after the applicable idle timeout.
static int32_t sleep_timeout_for_state(void) {
  switch (s_display.state) {
  case DISPLAY_STATE_PLAYING:
    return s_sleep_playing_s;
  case DISPLAY_STATE_STANDBY:
  case DISPLAY_STATE_PAUSED:
  case DISPLAY_STATE_CONNECTED:
    return s_sleep_standby_s;
  default:
    return -1; // splash / fatal: never auto-blank
  }
}

static bool display_should_blank(int64_t now) {
  if (s_power_hold) {
    return true;
  }
  int32_t timeout_s = sleep_timeout_for_state();
  if (timeout_s < 0) {
    return false; // Never
  }
  if (s_display.state == DISPLAY_STATE_SPLASH) {
    return false; // keep splash visible for its full duration
  }
  if (s_display.state == DISPLAY_STATE_FATAL) {
    return false; // fatal error stays on until power-cycle
  }
  if (s_power_off_msg) {
    return false; // keep “已关机” visible for its linger
  }
  // Keep the standby WiFi-status screen visible while the device is actively
  // connecting or awaiting provisioning (the user needs to read the status /
  // AP SSID). Only blank once WiFi is up — idle, waiting for AirPlay.
  if (s_display.state == DISPLAY_STATE_STANDBY &&
      (s_wifi_state == DISPLAY_WIFI_CONNECTING ||
       s_wifi_state == DISPLAY_WIFI_CONFIG)) {
    return false;
  }
  // PLAYING / PAUSED / CONNECTED / STANDBY (WiFi up) may blank.
  if (s_display.state != DISPLAY_STATE_PLAYING &&
      s_display.state != DISPLAY_STATE_PAUSED &&
      s_display.state != DISPLAY_STATE_CONNECTED &&
      s_display.state != DISPLAY_STATE_STANDBY) {
    return false;
  }
  return s_display.last_activity_us != 0 &&
         now - s_display.last_activity_us > (int64_t)timeout_s * 1000000;
}

static bool splash_active(void) {
  return s_display.state == DISPLAY_STATE_SPLASH && s_splash_end_us != 0;
}

// cubic-bezier(0, 0, 0.2, 1) — ease-out only (no ease-in), iOS/Material
// decelerate.
static float ease_out_bezier(float t) {
  if (t <= 0.f) {
    return 0.f;
  }
  if (t >= 1.f) {
    return 1.f;
  }
  const float x1 = 0.f;
  const float y1 = 0.f;
  const float x2 = 0.2f;
  const float y2 = 1.f;
  float u = t;
  for (int i = 0; i < 6; i++) {
    float uu = 1.f - u;
    float bx = 3.f * uu * uu * u * x1 + 3.f * uu * u * u * x2 + u * u * u;
    float dx = 3.f * uu * uu * x1 + 6.f * uu * u * (x2 - x1) +
               3.f * u * u * (1.f - x2);
    if (fabsf(dx) < 1e-6f) {
      break;
    }
    u -= (bx - t) / dx;
    if (u < 0.f) {
      u = 0.f;
    } else if (u > 1.f) {
      u = 1.f;
    }
  }
  float uu = 1.f - u;
  return 3.f * uu * uu * u * y1 + 3.f * uu * u * u * y2 + u * u * u;
}

static float vol_anim_value_at(int64_t now) {
  if (!s_vol_anim_inited) {
    return (float)s_display.volume_percent;
  }
  if (s_vol_anim_start_us == 0) {
    return s_vol_anim_to;
  }
  float t = (float)(now - s_vol_anim_start_us) / ((float)VOL_ANIM_MS * 1000.f);
  if (t <= 0.f) {
    return s_vol_anim_from;
  }
  if (t >= 1.f) {
    return s_vol_anim_to;
  }
  float e = ease_out_bezier(t);
  return s_vol_anim_from + (s_vol_anim_to - s_vol_anim_from) * e;
}

static bool vol_anim_busy(int64_t now) {
  if (!s_vol_anim_inited || s_vol_anim_start_us == 0) {
    return false;
  }
  if (fabsf(s_vol_anim_to - s_vol_anim_from) < 0.01f) {
    return false;
  }
  return (now - s_vol_anim_start_us) < (int64_t)VOL_ANIM_MS * 1000;
}

static bool vol_overlay_active(int64_t now) {
  bool linger =
      (s_display.volume_change_us != 0 &&
       now - s_display.volume_change_us < (int64_t)VOL_OVERLAY_MS * 1000);
  return linger || vol_anim_busy(now);
}

static void vol_anim_retarget(float target, int64_t now) {
  if (target < 0.f) {
    target = 0.f;
  } else if (target > 100.f) {
    target = 100.f;
  }
  if (!s_vol_anim_inited) {
    s_vol_anim_from = target;
    s_vol_anim_to = target;
    s_vol_anim_start_us = now;
    s_vol_anim_inited = true;
    return;
  }
  // Continue from the live animated position — never snap or cancel.
  float cur = vol_anim_value_at(now);
  s_vol_anim_from = cur;
  s_vol_anim_to = target;
  s_vol_anim_start_us = now;
}

static void draw_volume_overlay_at(int64_t now, int ox) {
  int disp_w = u8g2_GetDisplayWidth(&s_u8g2);
  int disp_h = u8g2_GetDisplayHeight(&s_u8g2);
  int cx = disp_w / 2 + ox;
  int cy = disp_h / 2;
  int rad = (disp_w < disp_h ? disp_w : disp_h) / 2 - 4;
  if (rad < 10) {
    rad = 10;
  }
  float anim = vol_anim_value_at(now);
  if (anim < 0.f) {
    anim = 0.f;
  } else if (anim > 100.f) {
    anim = 100.f;
  }
  if (anim > 0.02f) {
    const int stroke = 6;
    int r0 = rad - (stroke - 1);
    if (r0 < 1) {
      r0 = 1;
    }
    if (anim >= 99.98f) {
      for (int r = r0; r <= rad; r++) {
        u8g2_DrawArc(&s_u8g2, cx, cy, r, 0, 0);
      }
    } else {
      float len_f = anim * 255.f / 100.f;
      uint8_t len = (uint8_t)(len_f + 0.5f);
      if (len == 0) {
        len = 1;
      }
      uint8_t start = (uint8_t)(64 - len);
      uint8_t end = 64;
      for (int r = r0; r <= rad; r++) {
        u8g2_DrawArc(&s_u8g2, cx, cy, r, start, end);
      }
    }
  }
  unsigned num_pct = (unsigned)(anim + 0.5f);
  if (num_pct > 100u) {
    num_pct = 100u;
  }
  char num[8];
  snprintf(num, sizeof(num), "%u", num_pct);
#if defined(CONFIG_DISPLAY_CJK_FONT)
  u8g2_SetFont(&s_u8g2, u8g2_font_wqy13_t_gb2312);
  int nw = u8g2_GetUTF8Width(&s_u8g2, num) * 2;
  int asc = u8g2_GetAscent(&s_u8g2);
  int nx = cx - nw / 2;
  int ny = cy + asc;
  u8g2_DrawUTF8X2(&s_u8g2, nx, ny, num);
#else
  u8g2_SetFont(&s_u8g2, u8g2_font_t0_16b_tf);
  int nw = u8g2_GetUTF8Width(&s_u8g2, num) * 2;
  int asc = u8g2_GetAscent(&s_u8g2);
  u8g2_DrawUTF8X2(&s_u8g2, cx - nw / 2, cy + asc, num);
#endif
}

static void draw_mode_overlay_at(display_input_mode_t mode, int ox) {
  int disp_w = u8g2_GetDisplayWidth(&s_u8g2);
  int disp_h = u8g2_GetDisplayHeight(&s_u8g2);
  const uint8_t *bits = NULL;
  unsigned int iw = 0, ih = 0;
  const char *label_zh = "";
  const char *label_en = "";
  switch (mode) {
  case DISPLAY_INPUT_BT:
    label_zh = "蓝牙";
    label_en = "Bluetooth";
#if defined(DISPLAY_MODE_ICON_BT)
    bits = mode_bt_bits;
    iw = mode_bt_width;
    ih = mode_bt_height;
#endif
    break;
  case DISPLAY_INPUT_AIRPLAY:
    label_zh = "AirPlay";
    label_en = "AirPlay";
#if defined(DISPLAY_MODE_ICON_AIRPLAY)
    bits = mode_airplay_bits;
    iw = mode_airplay_width;
    ih = mode_airplay_height;
#endif
    break;
  case DISPLAY_INPUT_USB:
    label_zh = "USB";
    label_en = "USB";
#if defined(DISPLAY_MODE_ICON_USB)
    bits = mode_usb_bits;
    iw = mode_usb_width;
    ih = mode_usb_height;
#endif
    break;
  case DISPLAY_INPUT_AUX:
    label_zh = "AUX";
    label_en = "AUX";
#if defined(DISPLAY_MODE_ICON_AUX)
    bits = mode_aux_bits;
    iw = mode_aux_width;
    ih = mode_aux_height;
#endif
    break;
  default:
    break;
  }
  if (bits && iw && ih) {
    int x = ((int)disp_w - (int)iw) / 2 + ox;
    int y = ((int)disp_h - (int)ih) / 2;
    if (y < 0) {
      y = 0;
    }
    u8g2_DrawXBM(&s_u8g2, x, y, (int)iw, (int)ih, bits);
  } else if (mode != DISPLAY_INPUT_NONE) {
    bool zh = (s_language[0] == 'z');
#if !defined(CONFIG_DISPLAY_CJK_FONT)
    zh = false;
#endif
    const char *label = zh ? label_zh : label_en;
#if defined(CONFIG_DISPLAY_CJK_FONT)
    u8g2_SetFont(&s_u8g2, zh ? u8g2_font_wqy13_t_gb2312 : u8g2_font_t0_16b_tf);
#else
    u8g2_SetFont(&s_u8g2, u8g2_font_t0_16b_tf);
#endif
    int lw = u8g2_GetUTF8Width(&s_u8g2, label);
    u8g2_DrawUTF8(&s_u8g2, (disp_w - lw) / 2 + ox, disp_h / 2 + 4, label);
  }
}

static void draw_page_at(page_kind_t page, display_input_mode_t mode,
                         int64_t now, int ox) {
  if (page == PAGE_VOL) {
    draw_volume_overlay_at(now, ox);
  } else if (page == PAGE_MODE) {
    draw_mode_overlay_at(mode, ox);
  }
  // PAGE_BASE: blank during push (standby is restored after the slide).
}

static bool page_slide_busy(int64_t now) {
  return s_slide.active &&
         (now - s_slide.start_us) < (int64_t)PAGE_SLIDE_MS * 1000;
}

static void page_slide_begin(slide_dir_t dir, page_kind_t from, page_kind_t to,
                             display_input_mode_t from_mode,
                             display_input_mode_t to_mode, int64_t now) {
  if (from == to && from_mode == to_mode && to != PAGE_MODE) {
    return;
  }
  if (from == to && to == PAGE_MODE && from_mode == to_mode) {
    return;
  }
  if (s_slide.active) {
    // Finish the in-flight push instantly so the next one starts cleanly.
    s_page_showing = s_slide.to;
    if (s_slide.to == PAGE_MODE) {
      s_page_mode = s_slide.to_mode;
    } else if (s_slide.to == PAGE_BASE) {
      s_page_mode = DISPLAY_INPUT_NONE;
    }
    if (s_slide.to != PAGE_BASE) {
      s_page_push_dir = s_slide.dir;
    }
  }
  s_slide.active = true;
  s_slide.dir = dir;
  s_slide.from = from;
  s_slide.to = to;
  s_slide.from_mode = from_mode;
  s_slide.to_mode = to_mode;
  s_slide.start_us = now;
}

static slide_dir_t slide_opposite(slide_dir_t dir) {
  return (dir == SLIDE_LEFT) ? SLIDE_RIGHT : SLIDE_LEFT;
}

static void page_slide_sync(int64_t now, bool vol_on, bool mode_on) {
  if (s_slide.active) {
    if (!page_slide_busy(now)) {
      s_page_showing = s_slide.to;
      if (s_slide.to == PAGE_MODE) {
        s_page_mode = s_slide.to_mode;
        s_page_push_dir = s_slide.dir;
      } else if (s_slide.to == PAGE_VOL) {
        s_page_push_dir = s_slide.dir;
      } else {
        s_page_mode = DISPLAY_INPUT_NONE;
      }
      s_slide.active = false;
    } else {
      return;
    }
  }

  page_kind_t want = vol_on ? PAGE_VOL : (mode_on ? PAGE_MODE : PAGE_BASE);
  display_input_mode_t want_mode =
      (want == PAGE_MODE) ? s_mode_overlay : DISPLAY_INPUT_NONE;

  bool mode_swap =
      (want == PAGE_MODE && s_page_showing == PAGE_MODE &&
       want_mode != s_page_mode && want_mode != DISPLAY_INPUT_NONE);
  if (want == s_page_showing && !mode_swap) {
    return;
  }

  // Enter mode = left push; enter volume = right push. Returning to base (or
  // reversing mode↔volume) uses the opposite of the push that got us here.
  slide_dir_t dir;
  if (want == PAGE_MODE) {
    dir = SLIDE_LEFT;
  } else if (want == PAGE_VOL) {
    dir = SLIDE_RIGHT;
  } else {
    dir = slide_opposite(s_page_push_dir);
  }

  display_input_mode_t from_mode =
      (s_page_showing == PAGE_MODE) ? s_page_mode : DISPLAY_INPUT_NONE;
  page_slide_begin(dir, s_page_showing, want, from_mode, want_mode, now);
}

static bool page_slide_draw(int64_t now, int disp_w) {
  if (!s_slide.active) {
    return false;
  }
  float t = (float)(now - s_slide.start_us) / ((float)PAGE_SLIDE_MS * 1000.f);
  if (t < 0.f) {
    t = 0.f;
  }
  if (t > 1.f) {
    t = 1.f;
  }
  float e = ease_out_bezier(t);
  int old_x;
  int new_x;
  if (s_slide.dir == SLIDE_LEFT) {
    // New from left (−W→0), old to right (0→+W).
    new_x = (int)((e - 1.f) * (float)disp_w);
    old_x = (int)(e * (float)disp_w);
  } else {
    // New from right (+W→0), old to left (0→−W).
    new_x = (int)((1.f - e) * (float)disp_w);
    old_x = (int)(-e * (float)disp_w);
  }
  draw_page_at(s_slide.from, s_slide.from_mode, now, old_x);
  draw_page_at(s_slide.to, s_slide.to_mode, now, new_x);
  if (s_slide.to == PAGE_VOL || s_slide.from == PAGE_VOL) {
    s_vol_overlay_drawn = true;
  }
  return true;
}

/** Apply session UI state, or queue it until the boot splash finishes. */
static void set_session_state(display_state_t state) {
  if (splash_active()) {
    s_post_splash_state = state;
    s_display.dirty = true;
    return;
  }
  s_display.state = state;
}

static void start_mode_overlay_now(display_input_mode_t mode, int64_t now) {
  if (mode == DISPLAY_INPUT_NONE) {
    return;
  }
  s_mode_overlay = mode;
  s_mode_overlay_us = now;
  s_display.dirty = true;
}

static void start_effect_overlay_now(const char *zh, const char *en,
                                     int64_t now) {
  if (zh && zh[0]) {
    strlcpy(s_effect_zh, zh, sizeof(s_effect_zh));
  } else {
    s_effect_zh[0] = '\0';
  }
  if (en && en[0]) {
    strlcpy(s_effect_en, en, sizeof(s_effect_en));
  } else {
    s_effect_en[0] = '\0';
  }
  if (!s_effect_zh[0] && !s_effect_en[0]) {
    return;
  }
  s_effect_overlay = true;
  s_effect_overlay_us = now;
  // Pause any in-progress mode icon; resume after effect if needed.
  if (s_mode_overlay != DISPLAY_INPUT_NONE) {
    if (s_mode_after_effect == DISPLAY_INPUT_NONE) {
      s_mode_after_effect = s_mode_overlay;
    }
    s_mode_overlay = DISPLAY_INPUT_NONE;
  }
  s_display.dirty = true;
}

static void finish_splash(int64_t now) {
  s_display.state = s_post_splash_state;
  s_display.last_activity_us = now;
  s_splash_end_us = 0;
  s_post_splash_state = DISPLAY_STATE_STANDBY;
  // Boot order: effect (if any) → mode icon.
  if (s_deferred_effect) {
    start_effect_overlay_now(s_deferred_effect_zh, s_deferred_effect_en, now);
    s_deferred_effect = false;
    if (s_deferred_mode != DISPLAY_INPUT_NONE) {
      s_mode_after_effect = s_deferred_mode;
      s_deferred_mode = DISPLAY_INPUT_NONE;
    }
  } else if (s_deferred_mode != DISPLAY_INPUT_NONE) {
    start_mode_overlay_now(s_deferred_mode, now);
    s_deferred_mode = DISPLAY_INPUT_NONE;
  }
  // Stale volume-ring timestamps from boot would flash briefly — drop them.
  s_display.volume_change_us = 0;
  s_display.dirty = true;
}

static void display_render(void) {
  int64_t now = esp_timer_get_time();

  // Splash always runs its full duration; queued session/mode UI applies after.
  if (s_display.state == DISPLAY_STATE_SPLASH && s_splash_end_us != 0 &&
      now >= s_splash_end_us) {
    finish_splash(now);
  }

  // Power the OLED off when paused/disconnected and idle for the timeout.
  if (display_should_blank(now)) {
    if (!s_display_blank) {
      u8g2_SetPowerSave(&s_u8g2, 1); // display off (power save)
      s_display_blank = true;
    }
    s_vol_overlay_drawn = false;
    return;
  }
  if (s_display_blank) {
    u8g2_SetPowerSave(&s_u8g2, 0); // display on
    s_display_blank = false;
  }

  u8g2_ClearBuffer(&s_u8g2);

  int disp_w = u8g2_GetDisplayWidth(&s_u8g2);
  int disp_h = u8g2_GetDisplayHeight(&s_u8g2);
  bool splash = (s_display.state == DISPLAY_STATE_SPLASH);
  bool power_off_msg =
      (!splash && s_power_off_msg && s_power_off_msg_us != 0 &&
       now - s_power_off_msg_us < (int64_t)POWER_OFF_MSG_MS * 1000);
  if (!power_off_msg && s_power_off_msg && !splash) {
    s_power_off_msg = false;
    s_power_hold = true;
  }
  bool vol_overlay = (!splash && !power_off_msg && vol_overlay_active(now));
  bool effect_overlay =
      (!splash && !power_off_msg && s_effect_overlay &&
       s_effect_overlay_us != 0 &&
       now - s_effect_overlay_us < (int64_t)EFFECT_OVERLAY_MS * 1000);
  if (!effect_overlay && s_effect_overlay && !splash) {
    s_effect_overlay = false;
    // Boot / queued: mode icon after effect.
    if (s_mode_after_effect != DISPLAY_INPUT_NONE) {
      start_mode_overlay_now(s_mode_after_effect, now);
      s_mode_after_effect = DISPLAY_INPUT_NONE;
    }
  }
  bool mode_overlay =
      (!splash && !effect_overlay && s_mode_overlay != DISPLAY_INPUT_NONE &&
       s_mode_overlay_us != 0 &&
       now - s_mode_overlay_us < (int64_t)MODE_OVERLAY_MS * 1000);
  if (!mode_overlay && s_mode_overlay != DISPLAY_INPUT_NONE && !splash &&
      !effect_overlay && !s_effect_overlay) {
    s_mode_overlay = DISPLAY_INPUT_NONE;
  }

  // Full-screen volume ring replaces normal content while active.
  // Arc starts at the top (12 o'clock) and grows clockwise. u8g2_DrawArc
  // angles are 0..255 CCW from 3 o'clock (top = 64), so a clockwise sweep
  // of length L from the top is DrawArc((64-L)&0xFF, 64).
  if (power_off_msg && s_display.state != DISPLAY_STATE_FATAL) {
    s_scroll.active = false;
    const char *zh = "已关机";
    const char *en = "POWER OFF";
#if defined(CONFIG_DISPLAY_CJK_FONT)
    u8g2_SetFont(&s_u8g2, u8g2_font_wqy13_t_gb2312);
    int nw = u8g2_GetUTF8Width(&s_u8g2, zh) * 2;
    int asc = u8g2_GetAscent(&s_u8g2);
    int nx = (disp_w - nw) / 2;
    if (nx < 0) {
      nx = 0;
    }
    u8g2_DrawUTF8X2(&s_u8g2, nx, 10 + asc * 2, zh);
#else
    u8g2_SetFont(&s_u8g2, u8g2_font_t0_16b_tf);
    int nw = u8g2_GetUTF8Width(&s_u8g2, zh) * 2;
    int asc = u8g2_GetAscent(&s_u8g2);
    int nx = (disp_w - nw) / 2;
    if (nx < 0) {
      nx = 0;
    }
    u8g2_DrawUTF8X2(&s_u8g2, nx, 10 + asc * 2, zh);
#endif
    u8g2_SetFont(&s_u8g2, u8g2_font_t0_16b_tf);
    int ew = u8g2_GetUTF8Width(&s_u8g2, en);
    int ex = (disp_w - ew) / 2;
    if (ex < 0) {
      ex = 0;
    }
    u8g2_DrawUTF8(&s_u8g2, ex, disp_h - 8, en);
    u8g2_SendBuffer(&s_u8g2);
    return;
  }

  // Mode ↔ volume ↔ base page push (ease-out). Runs before static overlays.
  if (s_display.state != DISPLAY_STATE_FATAL) {
    page_slide_sync(now, vol_overlay, mode_overlay);
    if (page_slide_draw(now, disp_w)) {
      s_scroll.active = false;
      u8g2_SendBuffer(&s_u8g2);
      return;
    }
  }

  if (vol_overlay && s_display.state != DISPLAY_STATE_FATAL) {
    s_scroll.active = false;
    s_page_showing = PAGE_VOL;
    draw_volume_overlay_at(now, 0);
    s_vol_overlay_drawn = true;
    u8g2_SendBuffer(&s_u8g2);
    return;
  }

  // Full-screen sound-effect overlay: Chinese ~32px (2× CJK) + English 16px.
  if (effect_overlay && s_display.state != DISPLAY_STATE_FATAL) {
    s_scroll.active = false;
    const char *zh = s_effect_zh[0] ? s_effect_zh : NULL;
    const char *en = s_effect_en[0] ? s_effect_en : NULL;
#if defined(CONFIG_DISPLAY_CJK_FONT)
    if (zh) {
      u8g2_SetFont(&s_u8g2, u8g2_font_wqy13_t_gb2312);
      int nw = u8g2_GetUTF8Width(&s_u8g2, zh) * 2;
      int asc = u8g2_GetAscent(&s_u8g2);
      int nx = (disp_w - nw) / 2;
      if (nx < 0) {
        nx = 0;
      }
      // Upper half: 2×13 ≈ 26px glyph; sit near visual 32px band.
      int ny = 10 + asc * 2;
      u8g2_DrawUTF8X2(&s_u8g2, nx, ny, zh);
    }
#else
    if (zh) {
      u8g2_SetFont(&s_u8g2, u8g2_font_t0_16b_tf);
      int nw = u8g2_GetUTF8Width(&s_u8g2, zh) * 2;
      int asc = u8g2_GetAscent(&s_u8g2);
      int nx = (disp_w - nw) / 2;
      if (nx < 0) {
        nx = 0;
      }
      u8g2_DrawUTF8X2(&s_u8g2, nx, 10 + asc * 2, zh);
    }
#endif
    if (en) {
      u8g2_SetFont(&s_u8g2, u8g2_font_t0_16b_tf);
      int ew = u8g2_GetUTF8Width(&s_u8g2, en);
      int ex = (disp_w - ew) / 2;
      if (ex < 0) {
        ex = 0;
      }
      u8g2_DrawUTF8(&s_u8g2, ex, disp_h - 8, en);
    }
    u8g2_SendBuffer(&s_u8g2);
    return;
  }

  // Full-screen input-mode overlay (icon or bilingual text).
  if (mode_overlay && s_display.state != DISPLAY_STATE_FATAL) {
    s_scroll.active = false;
    s_page_showing = PAGE_MODE;
    s_page_mode = s_mode_overlay;
    draw_mode_overlay_at(s_mode_overlay, 0);
    u8g2_SendBuffer(&s_u8g2);
    return;
  }

  // If an overlay just ended but the return push has not started yet (e.g.
  // effect took priority for a frame), kick the reverse slide instead of
  // snapping the page state.
  if (s_page_showing != PAGE_BASE && !s_slide.active &&
      s_display.state != DISPLAY_STATE_FATAL) {
    page_slide_sync(now, false, false);
    if (page_slide_draw(now, disp_w)) {
      s_scroll.active = false;
      u8g2_SendBuffer(&s_u8g2);
      return;
    }
  }

  switch (s_display.state) {
  case DISPLAY_STATE_FATAL: {
    s_scroll.active = false;
    bool zh = (s_language[0] == 'z');
#if !defined(CONFIG_DISPLAY_CJK_FONT)
    zh = false;
#endif
    const char *l1 = zh ? "系统异常" : "System Error";
    const char *l2 = zh ? "请断电重启" : "Power cycle to reboot";
#if defined(CONFIG_DISPLAY_CJK_FONT)
    u8g2_SetFont(&s_u8g2, zh ? u8g2_font_wqy13_t_gb2312 : u8g2_font_t0_16b_tf);
#else
    u8g2_SetFont(&s_u8g2, u8g2_font_t0_16b_tf);
#endif
    int w1 = u8g2_GetUTF8Width(&s_u8g2, l1);
    u8g2_DrawUTF8(&s_u8g2, (disp_w - w1) / 2, disp_h / 2 - 4, l1);
#if defined(CONFIG_DISPLAY_CJK_FONT)
    u8g2_SetFont(&s_u8g2, zh ? u8g2_font_wqy13_t_gb2312 : u8g2_font_6x12_tf);
#else
    u8g2_SetFont(&s_u8g2, u8g2_font_6x12_tf);
#endif
    int w2 = u8g2_GetUTF8Width(&s_u8g2, l2);
    u8g2_DrawUTF8(&s_u8g2, (disp_w - w2) / 2, disp_h / 2 + 14, l2);
    break;
  }

  case DISPLAY_STATE_SPLASH: {
    s_scroll.active = false;
#if defined(CONFIG_DISPLAY_SPLASH) && defined(DISPLAY_SPLASH_EMBEDDED)
    // Full-screen 1bpp splash; firmware version centered in the bottom 8px.
    int x = (disp_w - (int)splash_width) / 2;
    int y = 0;
    if (x < 0) {
      x = 0;
    }
    u8g2_DrawXBM(&s_u8g2, x, y, (int)splash_width, (int)splash_height,
                 splash_bits);
    // Clear the bottom 8px strip so the logo doesn't collide with the version,
    // then draw "vX.Y" centered.
    int strip_y = u8g2_GetDisplayHeight(&s_u8g2) - 8;
    if (strip_y < 0) {
      strip_y = 0;
    }
    u8g2_SetDrawColor(&s_u8g2, 0);
    u8g2_DrawBox(&s_u8g2, 0, strip_y, disp_w, 8);
    u8g2_SetDrawColor(&s_u8g2, 1);
    if (s_firmware_ver[0]) {
      char ver[24];
      snprintf(ver, sizeof(ver), "v%s", s_firmware_ver);
      u8g2_SetFont(&s_u8g2, u8g2_font_helvR08_tf);
      int vw = u8g2_GetUTF8Width(&s_u8g2, ver);
      int vx = (disp_w - vw) / 2;
      if (vx < 0) {
        vx = 0;
      }
      // Baseline near the bottom of the 8px strip (ascent ≈ 7–8).
      u8g2_DrawUTF8(&s_u8g2, vx, strip_y + 7, ver);
    }
#else
    s_display.state = DISPLAY_STATE_STANDBY;
#endif
    break;
  }

  case DISPLAY_STATE_STANDBY: {
    // Idle screen layout (128x64):
    //   Title 16px | 6px | status 16px | 6px | 1px line | 1px | bottom bar
    char status[32];
    build_standby_status(status, sizeof(status));
    draw_standby_layout(disp_w, status);
    break;
  }

  case DISPLAY_STATE_CONNECTED: {
    // Same chrome as standby; status means an AirPlay/BT session is up.
    char status[32];
    build_session_connected_status(status, sizeof(status));
    draw_standby_layout(disp_w, status);
    break;
  }

  case DISPLAY_STATE_PLAYING:
  case DISPLAY_STATE_PAUSED: {
    s_scroll.active = false;
    bool bt_mode = (s_current_input == DISPLAY_INPUT_BT);
    bool paused = (s_display.state == DISPLAY_STATE_PAUSED);
    // BT has no reliable progress / pause UI — full width for title.
    int top_max_w = (!bt_mode && paused && !vol_overlay)
                        ? disp_w - PAUSE_INDICATOR_W
                        : (vol_overlay ? disp_w - VOL_INDICATOR_W : disp_w);

#if defined(CONFIG_DISPLAY_HEIGHT_32)
    // Compact 2-line layout: "Title - Artist" (scrolling) + footer
    char line[METADATA_STRING_MAX * 2 + 4];
    const char *title = s_display.title[0] ? s_display.title : "---";
    const char *artist = s_display.artist[0] ? s_display.artist : "";
    if (artist[0]) {
      snprintf(line, sizeof(line), "%s - %s", title, artist);
    } else {
      snprintf(line, sizeof(line), "%s", title);
    }

    u8g2_SetFont(&s_u8g2, DISPLAY_META_FONT);
    // Baseline 15: leave headroom so scroll clip (ascent+2) is not clamped to
    // 0.
    draw_scrolling_line(&s_u8g2, 0, 15, line, top_max_w);

    if (bt_mode) {
      u8g2_SetFont(&s_u8g2, u8g2_font_4x6_tf);
      const char *label = "BLUETOOTH MODE";
      int lw = u8g2_GetUTF8Width(&s_u8g2, label);
      int lx = (disp_w - lw) / 2;
      if (lx < 0) {
        lx = 0;
      }
      u8g2_DrawUTF8(&s_u8g2, lx, 30, label);
    } else {
      u8g2_SetFont(&s_u8g2, u8g2_font_5x8_tf);
      draw_progress(&s_u8g2, 30, get_estimated_position(),
                    s_display.duration_secs);
    }
#else
    // Full 4-line layout for 128x64 displays
    // Line 1: Title (baseline 15 — headroom for CJK scroll clip)
    u8g2_SetFont(&s_u8g2, DISPLAY_TITLE_FONT);
    draw_scrolling_line(&s_u8g2, 0, 15,
                        s_display.title[0] ? s_display.title : "---",
                        top_max_w);

    // Line 2: Artist
    u8g2_SetFont(&s_u8g2, DISPLAY_META_FONT);
    draw_scrolling_line(&s_u8g2, 1, 30,
                        s_display.artist[0] ? s_display.artist : "", disp_w);

    // Line 3: Album
    draw_scrolling_line(&s_u8g2, 2, 44,
                        s_display.album[0] ? s_display.album : "", disp_w);

    // Line 4: progress (AirPlay/USB) or BT mode label
    if (bt_mode) {
      u8g2_SetFont(&s_u8g2, u8g2_font_4x6_tf);
      const char *label = "BLUETOOTH MODE";
      int lw = u8g2_GetUTF8Width(&s_u8g2, label);
      int lx = (disp_w - lw) / 2;
      if (lx < 0) {
        lx = 0;
      }
      u8g2_DrawUTF8(&s_u8g2, lx, 62, label);
    } else {
      u8g2_SetFont(&s_u8g2, u8g2_font_5x8_tf);
      draw_progress(&s_u8g2, 62, get_estimated_position(),
                    s_display.duration_secs);
    }
#endif

    // Paused indicator (top-right) — AirPlay/USB only; not during volume ring.
    if (!bt_mode && paused && !vol_overlay) {
      u8g2_SetFont(&s_u8g2, u8g2_font_5x8_tf);
      const char *paused_str = "||";
      int w = u8g2_GetUTF8Width(&s_u8g2, paused_str);
      u8g2_DrawUTF8(&s_u8g2, disp_w - w, 8, paused_str);
    }
    break;
  }
  }

  s_vol_overlay_drawn = false;
  u8g2_SendBuffer(&s_u8g2);
}

// ============================================================================
// RTSP event callback
// ============================================================================

// Record activity (state change or volume adjustment) and wake the display
// task so it re-renders immediately, including pulling it out of the blanked
// (OLED off) sleep.
static void display_note_activity(void) {
  if (s_power_hold) {
    return; // SoC off — ignore RTSP/WiFi wakeups
  }
  s_display.last_activity_us = esp_timer_get_time();
  if (s_display_task) {
    xTaskNotifyGive(s_display_task);
  }
}

static void on_playback_event(playback_source_t source, playback_event_t event,
                              const playback_event_data_t *data,
                              void *user_data) {
  (void)source;
  (void)user_data;
  if (s_display.state == DISPLAY_STATE_FATAL) {
    return; // freeze UI until power-cycle
  }

  switch (event) {
  case PLAYBACK_EVENT_CONNECTED:
    set_session_state(DISPLAY_STATE_CONNECTED);
    memset(s_display.title, 0, sizeof(s_display.title));
    memset(s_display.artist, 0, sizeof(s_display.artist));
    memset(s_display.album, 0, sizeof(s_display.album));
    s_display.duration_secs = 0;
    s_display.position_secs = 0;
    s_display.sync_time_us = 0;
    s_display.dirty = true;
    scroll_reset();
    display_note_activity();
    break;

  case PLAYBACK_EVENT_PLAYING:
    set_session_state(DISPLAY_STATE_PLAYING);
    s_display.sync_time_us = esp_timer_get_time();
    s_display.dirty = true;
    display_note_activity();
    break;

  case PLAYBACK_EVENT_PAUSED:
    // Freeze position at current estimate before pausing
    s_display.position_secs = get_estimated_position();
    s_display.sync_time_us = 0;
    set_session_state(DISPLAY_STATE_PAUSED);
    s_display.dirty = true;
    display_note_activity();
    break;

  case PLAYBACK_EVENT_DISCONNECTED:
    set_session_state(DISPLAY_STATE_STANDBY);
    memset(s_display.title, 0, sizeof(s_display.title));
    memset(s_display.artist, 0, sizeof(s_display.artist));
    memset(s_display.album, 0, sizeof(s_display.album));
    s_display.duration_secs = 0;
    s_display.position_secs = 0;
    s_display.sync_time_us = 0;
    s_display.dirty = true;
    scroll_reset();
    display_note_activity();
    break;

  case PLAYBACK_EVENT_METADATA:
    if (data) {
      // Detect a real track change so we know when position=0 is legitimate
      // (start of a new track) vs. a spurious mid-song reset from AirPlay.
      bool track_changed = data->metadata.title[0] &&
                           strncmp(s_display.title, data->metadata.title,
                                   METADATA_STRING_MAX) != 0;

      bool text_changed = false;
      if (data->metadata.title[0]) {
        if (strncmp(s_display.title, data->metadata.title,
                    METADATA_STRING_MAX) != 0) {
          text_changed = true;
        }
        memcpy(s_display.title, data->metadata.title, METADATA_STRING_MAX);
        s_display.title[METADATA_STRING_MAX - 1] = '\0';
      }
      if (data->metadata.artist[0]) {
        if (strncmp(s_display.artist, data->metadata.artist,
                    METADATA_STRING_MAX) != 0) {
          text_changed = true;
        }
        memcpy(s_display.artist, data->metadata.artist, METADATA_STRING_MAX);
        s_display.artist[METADATA_STRING_MAX - 1] = '\0';
      }
      if (data->metadata.album[0]) {
        if (strncmp(s_display.album, data->metadata.album,
                    METADATA_STRING_MAX) != 0) {
          text_changed = true;
        }
        memcpy(s_display.album, data->metadata.album, METADATA_STRING_MAX);
        s_display.album[METADATA_STRING_MAX - 1] = '\0';
      }
      if (data->metadata.duration_secs) {
        s_display.duration_secs = data->metadata.duration_secs;
      }
      // AirPlay occasionally emits position_secs=0 mid-song without a track
      // change, which would reset the progress bar. Only accept 0 on an
      // actual track change; otherwise ignore it and keep the current
      // interpolated position.
      if (data->metadata.position_secs != 0 || track_changed) {
        s_display.position_secs = data->metadata.position_secs;
        s_display.sync_time_us = esp_timer_get_time();
      }
      // AirPlay stays on CONNECTED ("已连接") until PLAYING. BT promotes to
      // now-playing only when title/artist/album text is present.
      display_state_t sess =
          splash_active() ? s_post_splash_state : s_display.state;
      if (sess == DISPLAY_STATE_CONNECTED &&
          s_current_input == DISPLAY_INPUT_BT &&
          (s_display.title[0] || s_display.artist[0] || s_display.album[0])) {
        set_session_state(DISPLAY_STATE_PLAYING);
        display_note_activity();
      }
      // Fresh media text while blanked / idle wakes the OLED (BT path).
      if (text_changed) {
        display_note_activity();
      }
      s_display.dirty = true;
      if (text_changed) {
        scroll_restart();
      }
    }
    break;

  case PLAYBACK_EVENT_VOLUME:
    if (data) {
      uint8_t pct = data->volume.volume_percent;
      if (pct > 100) {
        pct = 100;
      }
      int64_t tnow = esp_timer_get_time();
      s_display.volume_percent = pct;
      s_display.volume_change_us = tnow;
      vol_anim_retarget((float)pct, tnow);
      s_display.dirty = true;
      display_note_activity();
    }
    break;
  }
}

// ============================================================================
// Display task
// ============================================================================

static void display_task(void *pvParameters) {
  (void)pvParameters;
  const TickType_t interval = pdMS_TO_TICKS(CONFIG_DISPLAY_UPDATE_MS);
  const TickType_t one_sec = pdMS_TO_TICKS(1000);
  const TickType_t scroll_interval = pdMS_TO_TICKS(SCROLL_INTERVAL_MS);
  const TickType_t overlay_interval = pdMS_TO_TICKS(OVERLAY_POLL_MS);
  const TickType_t vol_anim_interval = pdMS_TO_TICKS(VOL_ANIM_POLL_MS);

  // Initial render
  display_render();

  while (1) {
    // While the OLED is blanked (off), sleep until a state change or volume
    // event wakes us; no periodic refresh is needed.
    if (s_display_blank) {
      ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      s_display.dirty = false;
      display_render(); // un-blanks if activity reset the idle timer
      continue;
    }

    int64_t now = esp_timer_get_time();
    bool vol_active = vol_overlay_active(now);
    bool slide_active = page_slide_busy(now);

    if (s_scroll.active) {
      ulTaskNotifyTake(pdTRUE, scroll_interval);
      s_display.dirty = false;
      display_render();
      continue;
    }
    if (vol_active || slide_active) {
      ulTaskNotifyTake(pdTRUE, vol_anim_interval);
      s_display.dirty = false;
      display_render();
      continue;
    }
    if (s_vol_overlay_drawn) {
      // Overlay just expired: one render to clear it, then resume normal
      // cadence.
      s_display.dirty = false;
      display_render();
      continue;
    }
    if (s_display.state == DISPLAY_STATE_SPLASH ||
        s_display.state == DISPLAY_STATE_FATAL) {
      // Poll so splash → standby transitions on schedule; keep fatal visible.
      ulTaskNotifyTake(pdTRUE, interval);
      s_display.dirty = false;
      display_render();
      continue;
    }
    bool mode_ov =
        (s_mode_overlay != DISPLAY_INPUT_NONE && s_mode_overlay_us != 0 &&
         (esp_timer_get_time() - s_mode_overlay_us) <
             (int64_t)MODE_OVERLAY_MS * 1000);
    bool effect_ov = (s_effect_overlay && s_effect_overlay_us != 0 &&
                      (esp_timer_get_time() - s_effect_overlay_us) <
                          (int64_t)EFFECT_OVERLAY_MS * 1000);
    bool power_ov = (s_power_off_msg && s_power_off_msg_us != 0 &&
                     (esp_timer_get_time() - s_power_off_msg_us) <
                         (int64_t)POWER_OFF_MSG_MS * 1000);
    if (effect_ov || mode_ov || power_ov) {
      ulTaskNotifyTake(pdTRUE, overlay_interval);
      s_display.dirty = false;
      display_render();
      continue;
    }
    // Mode / effect / power-off msg timed out but the last SendBuffer may
    // still show them; idle path below only redraws on notify/dirty.
    if (s_mode_overlay != DISPLAY_INPUT_NONE || s_effect_overlay ||
        s_power_off_msg || s_slide.active) {
      s_display.dirty = false;
      display_render();
      continue;
    }
    bool is_playing = (s_display.state == DISPLAY_STATE_PLAYING);
    if (is_playing) {
      ulTaskNotifyTake(pdTRUE, one_sec);
      s_display.dirty = false;
      display_render();
      continue;
    }
    // Idle (paused/connected/standby). Wake on event, or periodically to
    // check the blank timeout; render only on a real change.
    uint32_t notified = ulTaskNotifyTake(pdTRUE, interval);
    bool want_blank = display_should_blank(esp_timer_get_time());
    if (want_blank != s_display_blank || notified || s_display.dirty) {
      s_display.dirty = false;
      display_render();
    }
  }
}

// ============================================================================
// Initialization
// ============================================================================

static void clamp_sleep_timeout(int32_t *seconds) {
  if (*seconds < -1) {
    *seconds = -1;
  }
  if (*seconds > 3600) {
    *seconds = 3600;
  }
}

void display_set_standby_sleep_timeout_s(int32_t seconds) {
  clamp_sleep_timeout(&seconds);
  s_sleep_standby_s = seconds;
  if (s_display_task) {
    xTaskNotifyGive(s_display_task);
  }
}

void display_set_playing_sleep_timeout_s(int32_t seconds) {
  clamp_sleep_timeout(&seconds);
  s_sleep_playing_s = seconds;
  if (s_display_task) {
    xTaskNotifyGive(s_display_task);
  }
}

int32_t display_get_standby_sleep_timeout_s(void) {
  return s_sleep_standby_s;
}

int32_t display_get_playing_sleep_timeout_s(void) {
  return s_sleep_playing_s;
}

// Back-compat wrappers (WebUI / older callers): standby timeout.
void display_set_sleep_timeout_s(int32_t seconds) {
  display_set_standby_sleep_timeout_s(seconds);
}

int32_t display_get_sleep_timeout_s(void) {
  return display_get_standby_sleep_timeout_s();
}

void display_set_language(const char *lang) {
  if (!lang) {
    return;
  }
  if (strcmp(lang, "zh") != 0 && strcmp(lang, "en") != 0) {
    return; // ignore unknown codes
  }
  s_language[0] = lang[0];
  s_language[1] = lang[1];
  s_language[2] = '\0';
  if (s_display_task) {
    xTaskNotifyGive(s_display_task);
  }
}

void display_get_language(char *buf, size_t len) {
  if (!buf || len == 0) {
    return;
  }
  strncpy(buf, s_language, len);
  buf[len - 1] = '\0';
}

void display_set_wifi_status(display_wifi_state_t state, const char *info) {
  s_wifi_state = state;
  if (info) {
    strlcpy(s_wifi_info, info, sizeof(s_wifi_info));
  } else {
    s_wifi_info[0] = '\0';
  }
  if (s_power_off_msg || s_power_hold) {
    return; // don't interrupt SoC power-off UI / blank hold
  }
  // A status change counts as activity so the OLED doesn't blank while the
  // user is reading it; display_note_activity() also wakes the render task.
  display_note_activity();
}

void display_set_wifi_ip(const char *ip) {
  if (ip) {
    strlcpy(s_wifi_ip, ip, sizeof(s_wifi_ip));
  } else {
    s_wifi_ip[0] = '\0';
  }
  if (s_power_off_msg || s_power_hold) {
    return;
  }
  if (s_display_task) {
    xTaskNotifyGive(s_display_task);
  }
}

void display_set_firmware_version(const char *ver) {
  if (ver) {
    strlcpy(s_firmware_ver, ver, sizeof(s_firmware_ver));
  }
  if (s_display_task) {
    xTaskNotifyGive(s_display_task);
  }
}

void display_set_title_mode(display_title_mode_t mode) {
  if (mode != DISPLAY_TITLE_MODEL && mode != DISPLAY_TITLE_DEVICE) {
    return;
  }
  s_title_mode = mode;
  if (s_display_task) {
    xTaskNotifyGive(s_display_task);
  }
}

display_title_mode_t display_get_title_mode(void) {
  return s_title_mode;
}

void display_request_redraw(void) {
  if (s_display_task) {
    xTaskNotifyGive(s_display_task);
  }
}

void display_show_fatal_error(void) {
  s_display.state = DISPLAY_STATE_FATAL;
  s_display.dirty = true;
  s_mode_overlay = DISPLAY_INPUT_NONE;
  s_mode_after_effect = DISPLAY_INPUT_NONE;
  s_deferred_mode = DISPLAY_INPUT_NONE;
  s_effect_overlay = false;
  s_deferred_effect = false;
  s_display.volume_change_us = 0;
  display_note_activity();
  // Render immediately if the task is not up yet (boot path).
  if (!s_display_task) {
    // display_init may not have finished; best-effort once the bus is up.
  } else {
    xTaskNotifyGive(s_display_task);
  }
}

void display_show_input_mode(display_input_mode_t mode) {
  if (mode == DISPLAY_INPUT_NONE || s_display.state == DISPLAY_STATE_FATAL) {
    return;
  }
  // Same source as already selected — refresh standby strings if needed, but
  // do not restart the full-screen MODE_* overlay (avoids AirPlay↔BT flap).
  bool same = (mode == s_current_input);
  s_current_input = mode;
  if (splash_active()) {
    // Keep splash exclusive; show MODE_* after splash (+ effect) ends.
    if (!same || s_deferred_mode == DISPLAY_INPUT_NONE) {
      s_deferred_mode = mode;
    }
    s_display.dirty = true;
    return;
  }
  // AUX / USB / BT idle: after the icon, land on standby chrome (center label
  // comes from build_standby_status). Clear any leftover now-playing fields.
  if (mode == DISPLAY_INPUT_AUX || mode == DISPLAY_INPUT_USB ||
      mode == DISPLAY_INPUT_BT) {
    if (s_display.state == DISPLAY_STATE_PLAYING ||
        s_display.state == DISPLAY_STATE_PAUSED ||
        s_display.state == DISPLAY_STATE_CONNECTED) {
      set_session_state(DISPLAY_STATE_STANDBY);
      memset(s_display.title, 0, sizeof(s_display.title));
      memset(s_display.artist, 0, sizeof(s_display.artist));
      memset(s_display.album, 0, sizeof(s_display.album));
      s_display.duration_secs = 0;
      s_display.position_secs = 0;
      s_display.sync_time_us = 0;
      scroll_reset();
    } else if (s_display.state != DISPLAY_STATE_SPLASH &&
               s_display.state != DISPLAY_STATE_FATAL) {
      set_session_state(DISPLAY_STATE_STANDBY);
    }
  }
  if (same) {
    // Still queue behind an active/deferred effect so boot can show the mode
    // icon after the EQ overlay even when the SoC mode did not change.
    if (s_effect_overlay || s_deferred_effect) {
      s_mode_after_effect = mode;
    }
    s_display.dirty = true;
    return;
  }
  // Effect overlay (or deferred) wins the screen first — queue mode after.
  if (s_effect_overlay || s_deferred_effect) {
    s_mode_after_effect = mode;
    s_display.dirty = true;
    display_note_activity();
    return;
  }
  start_mode_overlay_now(mode, esp_timer_get_time());
  display_note_activity();
  if (s_display_task) {
    xTaskNotifyGive(s_display_task);
  }
}

void display_show_effect(const char *zh_label, const char *en_name) {
  if (s_display.state == DISPLAY_STATE_FATAL) {
    return;
  }
  if ((!zh_label || !zh_label[0]) && (!en_name || !en_name[0])) {
    return;
  }
  if (splash_active()) {
    if (zh_label) {
      strlcpy(s_deferred_effect_zh, zh_label, sizeof(s_deferred_effect_zh));
    } else {
      s_deferred_effect_zh[0] = '\0';
    }
    if (en_name) {
      strlcpy(s_deferred_effect_en, en_name, sizeof(s_deferred_effect_en));
    } else {
      s_deferred_effect_en[0] = '\0';
    }
    s_deferred_effect = true;
    s_display.dirty = true;
    return;
  }
  start_effect_overlay_now(zh_label, en_name, esp_timer_get_time());
  display_note_activity();
  if (s_display_task) {
    xTaskNotifyGive(s_display_task);
  }
}

void display_show_power_off(void) {
  if (s_display.state == DISPLAY_STATE_FATAL) {
    return;
  }
  s_power_hold = false;
  s_power_off_msg = true;
  s_power_off_msg_us = esp_timer_get_time();
  s_effect_overlay = false;
  s_deferred_effect = false;
  s_mode_overlay = DISPLAY_INPUT_NONE;
  s_deferred_mode = DISPLAY_INPUT_NONE;
  s_mode_after_effect = DISPLAY_INPUT_NONE;
  s_display.volume_change_us = 0;
  set_session_state(DISPLAY_STATE_STANDBY);
  s_display.last_activity_us = s_power_off_msg_us;
  s_display.dirty = true;
  if (s_display_task) {
    xTaskNotifyGive(s_display_task);
  }
}

void display_enter_power_hold(void) {
  s_power_off_msg = false;
  s_power_hold = true;
  s_display.dirty = true;
  if (!s_display_blank) {
    u8g2_SetPowerSave(&s_u8g2, 1);
    s_display_blank = true;
  }
  if (s_display_task) {
    xTaskNotifyGive(s_display_task);
  }
}

void display_resume_boot_ui(void) {
  s_power_hold = false;
  s_power_off_msg = false;
  s_effect_overlay = false;
  s_deferred_effect = false;
  s_mode_overlay = DISPLAY_INPUT_NONE;
  s_deferred_mode = DISPLAY_INPUT_NONE;
  s_mode_after_effect = DISPLAY_INPUT_NONE;
  s_display.volume_change_us = 0;
  scroll_reset();
  set_session_state(DISPLAY_STATE_STANDBY);
#if defined(CONFIG_DISPLAY_SPLASH) && defined(DISPLAY_SPLASH_EMBEDDED)
  s_display.state = DISPLAY_STATE_SPLASH;
  s_post_splash_state = DISPLAY_STATE_STANDBY;
  s_splash_end_us =
      esp_timer_get_time() + (int64_t)CONFIG_DISPLAY_SPLASH_DURATION_MS * 1000;
#else
  s_display.state = DISPLAY_STATE_STANDBY;
  s_splash_end_us = 0;
#endif
  s_display.last_activity_us = esp_timer_get_time();
  s_display.dirty = true;
  if (s_display_blank) {
    u8g2_SetPowerSave(&s_u8g2, 0);
    s_display_blank = false;
  }
  if (s_display_task) {
    xTaskNotifyGive(s_display_task);
  }
}

void display_init(void *bus) {
#if defined(CONFIG_DISPLAY_BUS_SPI)
  ESP_LOGI(
      TAG, "Initializing OLED display (SPI: CLK=%d MOSI=%d CS=%d DC=%d RST=%d)",
      CONFIG_DISPLAY_SPI_CLK, CONFIG_DISPLAY_SPI_MOSI, CONFIG_DISPLAY_SPI_CS,
      CONFIG_DISPLAY_SPI_DC, CONFIG_DISPLAY_SPI_RST);

  u8g2_esp32_hal_t hal = U8G2_ESP32_HAL_DEFAULT;
  if (bus == NULL) {
    hal.bus.spi.clk = CONFIG_DISPLAY_SPI_CLK;
    hal.bus.spi.mosi = CONFIG_DISPLAY_SPI_MOSI;
  }
  hal.bus.spi.cs = CONFIG_DISPLAY_SPI_CS;
  hal.dc = CONFIG_DISPLAY_SPI_DC;
  hal.reset = CONFIG_DISPLAY_SPI_RST;
  u8g2_esp32_hal_init(hal);
  if (bus != NULL) {
    u8g2_esp32_hal_set_spi_host((spi_host_device_t)(intptr_t)bus);
  }

  // Setup u8g2 for the selected display driver and height (SPI)
#if defined(CONFIG_DISPLAY_DRIVER_SH1106)
#if defined(CONFIG_DISPLAY_HEIGHT_32)
  u8g2_Setup_sh1106_128x32_visionox_f(&s_u8g2, U8G2_R0, u8g2_esp32_spi_byte_cb,
                                      u8g2_esp32_gpio_and_delay_cb);
#else
  u8g2_Setup_sh1106_128x64_noname_f(&s_u8g2, U8G2_R0, u8g2_esp32_spi_byte_cb,
                                    u8g2_esp32_gpio_and_delay_cb);
#endif
#elif defined(CONFIG_DISPLAY_DRIVER_SSD1309)
  u8g2_Setup_ssd1309_128x64_noname0_f(&s_u8g2, U8G2_R0, u8g2_esp32_spi_byte_cb,
                                      u8g2_esp32_gpio_and_delay_cb);
#elif defined(CONFIG_DISPLAY_DRIVER_SH1107)
  u8g2_Setup_sh1107_seeed_128x128_f(&s_u8g2, U8G2_R0, u8g2_esp32_spi_byte_cb,
                                    u8g2_esp32_gpio_and_delay_cb);
#else // SSD1306 (default)
#if defined(CONFIG_DISPLAY_HEIGHT_32)
  u8g2_Setup_ssd1306_128x32_univision_f(
      &s_u8g2, U8G2_R0, u8g2_esp32_spi_byte_cb, u8g2_esp32_gpio_and_delay_cb);
#else
  u8g2_Setup_ssd1306_128x64_vcomh0_f(&s_u8g2, U8G2_R0, u8g2_esp32_spi_byte_cb,
                                     u8g2_esp32_gpio_and_delay_cb);
#endif
#endif

#else // I2C (default)
  ESP_LOGI(TAG, "Initializing OLED display (I2C: SDA=%d SCL=%d addr=0x%02x)",
           CONFIG_DISPLAY_I2C_SDA, CONFIG_DISPLAY_I2C_SCL,
           CONFIG_DISPLAY_I2C_ADDR);

  // Bus must be supplied by the board; display cannot init without one.
  if (bus == NULL) {
    ESP_LOGW(TAG, "No I2C bus supplied — display disabled");
    return;
  }
  i2c_master_bus_handle_t i2c_bus = (i2c_master_bus_handle_t)bus;

  // Probe for the display before attempting init. OLED controllers can take
  // up to 100ms to boot after power-on, so retry a few times with delays.
  bool display_found = false;
  for (int attempt = 0; attempt < 5; attempt++) {
    if (attempt > 0) {
      vTaskDelay(pdMS_TO_TICKS(50));
      i2c_master_bus_reset(i2c_bus);
    }
    if (i2c_master_probe(i2c_bus, CONFIG_DISPLAY_I2C_ADDR, 100) == ESP_OK) {
      display_found = true;
      break;
    }
    ESP_LOGD(TAG, "Display probe attempt %d failed", attempt + 1);
  }

  if (!display_found) {
    ESP_LOGW(
        TAG,
        "No OLED display at I2C addr 0x%02x after retries — display disabled",
        CONFIG_DISPLAY_I2C_ADDR);
    i2c_master_bus_reset(i2c_bus);
    // Scan the bus so the caller can see what is actually present
    ESP_LOGW(TAG, "Scanning I2C bus for devices...");
    bool found_any = false;
    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
      if (i2c_master_probe(i2c_bus, addr, 10) == ESP_OK) {
        ESP_LOGW(TAG, "  found device at 0x%02x", addr);
        found_any = true;
      }
    }
    if (!found_any) {
      ESP_LOGW(TAG, "  no devices found on I2C bus");
    }
    return;
  }

  // Configure the ESP32 HAL for I2C
  u8g2_esp32_hal_t hal = U8G2_ESP32_HAL_DEFAULT;
  u8g2_esp32_hal_init(hal);
  u8g2_esp32_hal_set_i2c_bus(i2c_bus);

  // Setup u8g2 for the selected display driver and height (I2C)
#if defined(CONFIG_DISPLAY_DRIVER_SH1106)
#if defined(CONFIG_DISPLAY_HEIGHT_32)
  u8g2_Setup_sh1106_i2c_128x32_visionox_f(
      &s_u8g2, U8G2_R0, u8g2_esp32_i2c_byte_cb, u8g2_esp32_gpio_and_delay_cb);
#else
  u8g2_Setup_sh1106_i2c_128x64_noname_f(
      &s_u8g2, U8G2_R0, u8g2_esp32_i2c_byte_cb, u8g2_esp32_gpio_and_delay_cb);
#endif
#elif defined(CONFIG_DISPLAY_DRIVER_SSD1309)
  u8g2_Setup_ssd1309_i2c_128x64_noname0_f(
      &s_u8g2, U8G2_R0, u8g2_esp32_i2c_byte_cb, u8g2_esp32_gpio_and_delay_cb);
#elif defined(CONFIG_DISPLAY_DRIVER_SH1107)
  u8g2_Setup_sh1107_i2c_seeed_128x128_f(
      &s_u8g2, U8G2_R0, u8g2_esp32_i2c_byte_cb, u8g2_esp32_gpio_and_delay_cb);
#else // SSD1306 (default)
#if defined(CONFIG_DISPLAY_HEIGHT_32)
  u8g2_Setup_ssd1306_i2c_128x32_univision_f(
      &s_u8g2, U8G2_R0, u8g2_esp32_i2c_byte_cb, u8g2_esp32_gpio_and_delay_cb);
#else
  u8g2_Setup_ssd1306_i2c_128x64_noname_f(
      &s_u8g2, U8G2_R0, u8g2_esp32_i2c_byte_cb, u8g2_esp32_gpio_and_delay_cb);
#endif
#endif

  // Set I2C address (u8x8 expects left-shifted 7-bit address)
  u8x8_SetI2CAddress(&s_u8g2.u8x8, CONFIG_DISPLAY_I2C_ADDR << 1);
#endif // DISPLAY_BUS

  u8g2_InitDisplay(&s_u8g2);
  u8g2_SetPowerSave(&s_u8g2, 0);

#ifdef CONFIG_DISPLAY_FLIP
  u8g2_SetFlipMode(&s_u8g2, 1);
#endif

  u8g2_ClearBuffer(&s_u8g2);
  u8g2_SendBuffer(&s_u8g2);

  // Initialize state: optional BMP splash, else straight to standby.
  s_display.dirty = true;
  s_display.last_activity_us = esp_timer_get_time();
#if defined(CONFIG_DISPLAY_SPLASH) && defined(DISPLAY_SPLASH_EMBEDDED)
  s_display.state = DISPLAY_STATE_SPLASH;
  s_post_splash_state = DISPLAY_STATE_STANDBY;
  s_deferred_mode = DISPLAY_INPUT_NONE;
  s_deferred_effect = false;
  s_mode_after_effect = DISPLAY_INPUT_NONE;
  s_effect_overlay = false;
  s_splash_end_us =
      esp_timer_get_time() + (int64_t)CONFIG_DISPLAY_SPLASH_DURATION_MS * 1000;
#else
  s_display.state = DISPLAY_STATE_STANDBY;
  s_splash_end_us = 0;
  s_deferred_effect = false;
  s_mode_after_effect = DISPLAY_INPUT_NONE;
  s_effect_overlay = false;
#endif

  // Load saved sleep timeouts (standby default 15 s, playing default Never)
  int32_t saved_sleep;
  if (settings_get_display_sleep(&saved_sleep) == ESP_OK) {
    s_sleep_standby_s = saved_sleep;
  }
  if (settings_get_display_sleep_playing(&saved_sleep) == ESP_OK) {
    s_sleep_playing_s = saved_sleep;
  }

  // Load saved UI language (defaults to "zh" if unset)
  char saved_lang[3] = {0};
  if (settings_get_language(saved_lang, sizeof(saved_lang)) == ESP_OK) {
    s_language[0] = saved_lang[0];
    s_language[1] = saved_lang[1];
    s_language[2] = '\0';
  }

  // Load standby title mode (defaults to product model)
  char saved_title[12] = {0};
  if (settings_get_title_mode(saved_title, sizeof(saved_title)) == ESP_OK) {
    if (strcmp(saved_title, "device") == 0) {
      s_title_mode = DISPLAY_TITLE_DEVICE;
    } else {
      s_title_mode = DISPLAY_TITLE_MODEL;
    }
  }

  // Start the display task first so its handle is valid before any RTSP event
  // (e.g. volume) arrives that needs to wake it.
  xTaskCreate(display_task, "display", 4096, NULL, 3, &s_display_task);

  // The OLED follows the selected hardware input, including local BT media.
  playback_events_register_per_source(on_playback_event, NULL);

  ESP_LOGI(TAG, "OLED display initialized");
}
