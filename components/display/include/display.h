// SPDX-FileCopyrightText: 2026 airplay-esp32 contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "sdkconfig.h"

#include <stdint.h>
#include <stddef.h>

/**
 * OLED display module - Shows track metadata, playback position &
 * progress bar. Registers as an RTSP event observer to receive metadata
 * updates automatically.
 *
 * When CONFIG_DISPLAY_ENABLED is not set, display_init() is an inline no-op
 * and no display code is compiled or linked.
 */

/**
 * WiFi status shown on the boot/standby screen. Pushed by the wifi layer so
 * the OLED can render connecting / connected / setup without depending on the
 * wifi component. Defined unconditionally so the no-op stubs (ST7789 /
 * display-disabled) can name the type.
 */
typedef enum {
  DISPLAY_WIFI_CONNECTING, //!< STA trying to join a saved network
  DISPLAY_WIFI_CONNECTED,  //!< STA got an IP; info = STA SSID
  DISPLAY_WIFI_CONFIG,     //!< AP up awaiting provisioning; info = AP SSID
} display_wifi_state_t;

/**
 * Standby-screen title source (OLED only). Persisted via NVS / WebUI.
 */
typedef enum {
  DISPLAY_TITLE_MODEL = 0,  //!< CONFIG_DEVICE_MODEL_DISP
  DISPLAY_TITLE_DEVICE = 1, //!< NVS AirPlay device name
} display_title_mode_t;

/**
 * Input-source mode overlay (OLED). Optical/coaxial map to AirPlay.
 */
typedef enum {
  DISPLAY_INPUT_NONE = 0,
  DISPLAY_INPUT_BT,
  DISPLAY_INPUT_AIRPLAY,
  DISPLAY_INPUT_USB,
  DISPLAY_INPUT_AUX,
} display_input_mode_t;

#ifdef CONFIG_DISPLAY_ENABLED

/**
 * Initialize the OLED display and register for RTSP events.
 *
 * @param bus  Pre-initialised bus handle to share with the board:
 *             - I2C mode: pass an i2c_master_bus_handle_t
 *             - SPI mode: pass (void*)(intptr_t)spi_host_device_t
 *             Pass NULL to let the display component initialise its own bus
 *             (uses the GPIO pins from Kconfig).
 */
void display_init(void *bus);

#if defined(CONFIG_PRODUCT_DSPBOX_PRO) && !defined(CONFIG_DISPLAY_DRIVER_ST7789)

/**
 * Set the OLED standby/idle sleep timeout (seconds): -1 = Never, 0 = blank
 * immediately, else the timeout in seconds. Applies to standby, connected,
 * and paused screens. Hot-reloads into the running display.
 */
void display_set_standby_sleep_timeout_s(int32_t seconds);

/**
 * Set the OLED sleep timeout used while playing (same encoding). Default Never.
 */
void display_set_playing_sleep_timeout_s(int32_t seconds);

int32_t display_get_standby_sleep_timeout_s(void);
int32_t display_get_playing_sleep_timeout_s(void);

/** @deprecated Prefer display_set_standby_sleep_timeout_s(). */
void display_set_sleep_timeout_s(int32_t seconds);

/** @deprecated Prefer display_get_standby_sleep_timeout_s(). */
int32_t display_get_sleep_timeout_s(void);

/**
 * Set the UI language ("zh" or "en"). Affects standby WiFi status strings.
 * Unknown codes are ignored. The ST7789/LVGL and display-disabled paths are
 * no-ops.
 */
void display_set_language(const char *lang);

/**
 * Get the current UI language code into buf (>= 3 bytes: 2-char code + NUL).
 */
void display_get_language(char *buf, size_t len);

/**
 * Set the WiFi status for the boot/standby screen. @param state per the enum
 * above; @param info the STA/AP SSID (or NULL). Stored; the display task
 * re-renders on change. The ST7789 / display-disabled paths are no-ops.
 */
void display_set_wifi_status(display_wifi_state_t state, const char *info);

/**
 * Set the current STA IP shown on the standby bottom bar (right). Pushed from
 * the wifi layer on GOT_IP; pass NULL to clear it.
 */
void display_set_wifi_ip(const char *ip);

/**
 * Set the product firmware version string shown on the splash screen
 * bottom 8px (rendered as "v<ver>"). Pushed from main before display_init().
 */
void display_set_firmware_version(const char *ver);

/**
 * Set the standby title mode (product model vs AirPlay device name).
 */
void display_set_title_mode(display_title_mode_t mode);

/**
 * Get the current standby title mode.
 */
display_title_mode_t display_get_title_mode(void);

/**
 * Wake the render task so a standby title that reads live NVS (device name)
 * picks up an external change without a full reboot.
 */
void display_request_redraw(void);

/**
 * Show a blocking fatal-error screen (bilingual). Used when the BP1048 SoC
 * does not respond at boot. The OLED stays on this screen until power-cycle.
 */
void display_show_fatal_error(void);

/**
 * Show a short full-screen input-mode overlay (icon if embedded, else
 * bilingual text). Auto-clears after ~1.5 s. Queued behind splash / effect
 * overlays when those are active (boot: splash → effect → mode).
 */
void display_show_input_mode(display_input_mode_t mode);

/**
 * Show a short full-screen sound-effect overlay: Chinese label (~32px via
 * 2× CJK) on top, English profile name (16px) below. Used at boot after
 * splash and whenever the BP1048 EQ profile index changes.
 */
void display_show_effect(const char *zh_label, const char *en_name);

/**
 * Show “已关机” / “POWER OFF” for ~1 s, then force the OLED into power-save
 * hold (stays blank until display_resume_boot_ui()).
 */
void display_show_power_off(void);

/**
 * Force OLED blank hold now (after the power-off message linger).
 */
void display_enter_power_hold(void);

/**
 * Leave OLED power-save hold and replay the boot splash (if enabled) so the
 * caller can queue effect + mode overlays afterward.
 */
void display_resume_boot_ui(void);

#else /* CONFIG_DISPLAY_DRIVER_ST7789 */

static inline void display_set_standby_sleep_timeout_s(int32_t seconds) {
  (void)seconds;
}
static inline void display_set_playing_sleep_timeout_s(int32_t seconds) {
  (void)seconds;
}
static inline int32_t display_get_standby_sleep_timeout_s(void) {
  return 15;
}
static inline int32_t display_get_playing_sleep_timeout_s(void) {
  return -1;
}
static inline void display_set_sleep_timeout_s(int32_t seconds) {
  (void)seconds;
}
static inline int32_t display_get_sleep_timeout_s(void) {
  return 15;
}
static inline void display_set_language(const char *lang) {
  (void)lang;
}
static inline void display_get_language(char *buf, size_t len) {
  if (buf && len > 2) {
    buf[0] = 'z';
    buf[1] = 'h';
    buf[2] = '\0';
  }
}
static inline void display_set_wifi_status(display_wifi_state_t state,
                                           const char *info) {
  (void)state;
  (void)info;
}
static inline void display_set_wifi_ip(const char *ip) {
  (void)ip;
}
static inline void display_set_firmware_version(const char *ver) {
  (void)ver;
}
static inline void display_set_title_mode(display_title_mode_t mode) {
  (void)mode;
}
static inline display_title_mode_t display_get_title_mode(void) {
  return DISPLAY_TITLE_MODEL;
}
static inline void display_request_redraw(void) {
}
static inline void display_show_fatal_error(void) {
}
static inline void display_show_input_mode(display_input_mode_t mode) {
  (void)mode;
}
static inline void display_show_effect(const char *zh_label,
                                       const char *en_name) {
  (void)zh_label;
  (void)en_name;
}
static inline void display_show_power_off(void) {
}
static inline void display_enter_power_hold(void) {
}
static inline void display_resume_boot_ui(void) {
}

#endif /* !CONFIG_DISPLAY_DRIVER_ST7789 */

#else /* !CONFIG_DISPLAY_ENABLED */

static inline void display_init(void *bus) {
  (void)bus;
}
static inline void display_set_standby_sleep_timeout_s(int32_t seconds) {
  (void)seconds;
}
static inline void display_set_playing_sleep_timeout_s(int32_t seconds) {
  (void)seconds;
}
static inline int32_t display_get_standby_sleep_timeout_s(void) {
  return 15;
}
static inline int32_t display_get_playing_sleep_timeout_s(void) {
  return -1;
}
static inline void display_set_sleep_timeout_s(int32_t seconds) {
  (void)seconds;
}
static inline int32_t display_get_sleep_timeout_s(void) {
  return 15;
}
static inline void display_set_language(const char *lang) {
  (void)lang;
}
static inline void display_get_language(char *buf, size_t len) {
  if (buf && len > 2) {
    buf[0] = 'z';
    buf[1] = 'h';
    buf[2] = '\0';
  }
}
static inline void display_set_wifi_status(display_wifi_state_t state,
                                           const char *info) {
  (void)state;
  (void)info;
}
static inline void display_set_wifi_ip(const char *ip) {
  (void)ip;
}
static inline void display_set_firmware_version(const char *ver) {
  (void)ver;
}
static inline void display_set_title_mode(display_title_mode_t mode) {
  (void)mode;
}
static inline display_title_mode_t display_get_title_mode(void) {
  return DISPLAY_TITLE_MODEL;
}
static inline void display_request_redraw(void) {
}
static inline void display_show_fatal_error(void) {
}
static inline void display_show_input_mode(display_input_mode_t mode) {
  (void)mode;
}
static inline void display_show_effect(const char *zh_label,
                                       const char *en_name) {
  (void)zh_label;
  (void)en_name;
}
static inline void display_show_power_off(void) {
}
static inline void display_enter_power_hold(void) {
}
static inline void display_resume_boot_ui(void) {
}

#endif
