#include "product_runtime.h"
#include "sdkconfig.h"
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE)
#include "bt_uart.h"
#include "bt_output_policy.h"
#include "name_follow.h"
#include "software_eq.h"
#include "calibration.h"
#include "driver/gpio.h"
#include "connect_service.h"
#endif
#ifdef CONFIG_ANYPLAY_CUBE_USB_HOST
#include "output_route.h"
#endif
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE) || defined(CONFIG_PRODUCT_DSPBOX_PRO)
#include "night_mode.h"
#endif
#if defined(CONFIG_PRODUCT_DSPBOX_PRO)
#include "bt_soc_uart.h"
#endif

esp_err_t product_runtime_init(void) {
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE)
  /* Release external EN/BOOT. Open drain never drives against WROOM USB
   * programmer controls. The separate UART2 TX9/RX10 stays high impedance
   * until a future explicit programming/logging operation owns that port. */
  gpio_set_level(GPIO_NUM_15, 1);
  gpio_set_level(GPIO_NUM_16, 1);
  gpio_config_t control = {
      .pin_bit_mask = (1ULL << 15) | (1ULL << 16),
      .mode = GPIO_MODE_OUTPUT_OD,
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_DISABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  esp_err_t gpio_err = gpio_config(&control);
  if (gpio_err != ESP_OK)
    return gpio_err;
  cube_calibration_init();
  esp_err_t err = software_eq_init();
  if (err != ESP_OK)
    return err;
  err = name_follow_init();
  if (err != ESP_OK)
    return err;
  err = connect_service_init();
  return err == ESP_OK ? bt_uart_init() : err;
#else
  return ESP_OK;
#endif
}
esp_err_t product_runtime_display_ready(void) {
#if defined(CONFIG_BT_SOC_UART_ENABLE)
  return bt_soc_uart_init();
#else
  return ESP_OK;
#endif
}
void product_volume_changed(float db) {
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE)
  bt_output_policy_airplay_volume_changed(db);
  bt_uart_volume_changed(db);
#else
  (void)db;
#endif
}
void product_set_local_mute(bool muted) {
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE)
  bt_output_policy_set_local_mute(muted);
#else
  (void)muted;
#endif
}
void product_set_playing(bool playing) {
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE)
  bt_uart_set_playing(playing);
#else
  (void)playing;
#endif
}
void product_track_update(const char *title, bool has_progress,
                          uint32_t position_ms, uint32_t duration_ms) {
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE)
  bt_uart_track_update(title, has_progress, position_ms, duration_ms);
#else
  (void)title;
  (void)has_progress;
  (void)position_ms;
  (void)duration_ms;
#endif
}
void product_track_reset(void) {
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE)
  bt_uart_track_reset();
#endif
}
void product_media_update(const char *title, const char *artist,
                          const char *album, bool has_progress,
                          uint32_t position_ms, uint32_t duration_ms) {
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE)
  bt_uart_media_update(title, artist, album, has_progress, position_ms,
                       duration_ms);
#else
  (void)title;
  (void)artist;
  (void)album;
  (void)has_progress;
  (void)position_ms;
  (void)duration_ms;
#endif
}
void product_output_progress(uint32_t sample_rate, uint8_t slot_bits) {
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE)
  bt_uart_output_progress(sample_rate, slot_bits);
#else
  (void)sample_rate;
  (void)slot_bits;
#endif
}
int32_t product_output_gain_q15(int32_t normal_q15) {
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE)
  if (!connect_service_authorized())
    return 0;
#ifdef CONFIG_ANYPLAY_CUBE_USB_HOST
  if (output_route_is_transitioning())
    return 0;
#endif
  normal_q15 = night_mode_limit_q15(normal_q15);
#ifdef CONFIG_ANYPLAY_CUBE_USB_HOST
  if (output_route_is_usb())
    return bt_output_policy_local_muted() ? 0 : normal_q15;
#endif
  return bt_output_policy_get_q15(normal_q15);
#else
  return normal_q15;
#endif
}
int32_t product_output_ramp_q15(int32_t current, int32_t target) {
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE)
  return bt_output_policy_ramp_q15(current, target);
#else
  if (current == target)
    return current;
  int32_t step = (target - current) / 256;
  if (!step)
    step = target > current ? 1 : -1;
  return current + step;
#endif
}
void product_output_report_q15(int32_t q15) {
#if defined(CONFIG_PRODUCT_ANYPLAY_CUBE)
  bt_output_policy_report_applied_q15(q15);
#else
  (void)q15;
#endif
}
