#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int esp_err_t;
#define ESP_OK                 0
#define CONFIG_LED_STATUS_GPIO 2
#define CONFIG_RGB_SEL_GPIO    47
enum { LED_OFF, LED_STEADY, LED_BLINK_SLOW, LED_BLINK_FAST };
static uint8_t s_brightness = 200, s_user_brightness = 200,
               s_runtime_limit = 100;
static uint8_t s_status_duty;
static uint8_t s_indicator_brightness = 38;
static unsigned persisted_indicator;
static bool s_initialized = true, s_led_power_save, s_status_on = true;
static int s_current_state, s_status_mode = LED_STEADY;
static unsigned persisted, rendered, pwm, mux;
static int save_error;
static char sequence[256];
static void note(char code) {
  size_t n = strlen(sequence);
  sequence[n] = code;
  sequence[n + 1] = 0;
}
static esp_err_t settings_set_led_brightness(uint8_t value) {
  if (save_error)
    return -1;
  persisted = value;
  return ESP_OK;
}
static esp_err_t settings_set_indicator_brightness(uint8_t value) {
  if (save_error)
    return -1;
  persisted_indicator = value;
  return ESP_OK;
}
static void status_led_set_duty(uint8_t duty) {
  pwm = duty;
  note('P');
}
static void status_led_set_mode(int mode) {
  s_status_mode = mode;
  if (mode == LED_OFF)
    pwm = 0;
  note('S');
}
static void rgb_led_clear(void) {
  note('C');
}
static void rgb_led_set_mode(int mode) {
  assert(mode == LED_OFF);
  note('R');
}
static void error_led_set(bool on) {
  assert(!on);
  note('E');
}
static void gpio_set_level(int pin, int level) {
  assert(pin == 47);
  mux = level;
  note('M');
}
static void render_state(int state) {
  (void)state;
  ++rendered;
  note('D');
  assert(s_brightness <= s_user_brightness);
}
#include "led_night_under_test.inc"
int main(void) {
  assert(led_get_indicator_brightness() == 38 &&
         cube_indicator_brightness() == 38);
  led_set_runtime_limit_percent(20);
  assert(cube_indicator_brightness() == 38);
  assert(s_brightness == 51 && led_get_brightness() == 200 && mux == 1);
  assert(!strncmp(sequence, "CMC", 3) && persisted == 0);
  sequence[0] = 0;
  led_set_runtime_limit_percent(0);
  assert(cube_indicator_brightness() == 0);
  assert(s_brightness == 0 && pwm == 0 && mux == 1);
  assert(!strncmp(sequence, "CMC", 3) && strstr(sequence, "SRE"));
  assert(led_set_brightness(150) == ESP_OK && persisted == 150 &&
         s_brightness == 0 && led_get_brightness() == 150);
  led_set_runtime_limit_percent(100);
  assert(cube_indicator_brightness() == 38);
  assert(led_set_indicator_brightness(255) == ESP_OK &&
         persisted_indicator == 255);
  assert(led_get_brightness() == 150 && cube_indicator_brightness() == 255);
  led_set_runtime_limit_percent(20);
  assert(cube_indicator_brightness() == 51 &&
         led_get_indicator_brightness() == 255);
  assert(led_set_brightness(0) == ESP_OK && cube_indicator_brightness() == 51);
  assert(led_set_brightness(150) == ESP_OK);
  led_set_runtime_limit_percent(100);
  assert(s_brightness == 150 && mux == 0);
  save_error = 1;
  assert(led_set_indicator_brightness(38) != ESP_OK &&
         led_get_indicator_brightness() == 255);
  assert(led_set_brightness(250) != ESP_OK && led_get_brightness() == 150);
  save_error = 0;
  s_led_power_save = true;
  assert(cube_indicator_brightness() == 0);
  unsigned before = rendered;
  led_set_runtime_limit_percent(20);
  assert(pwm == 0 && rendered == before);
  led_set_runtime_limit_percent(100);
  assert(pwm == 0 && rendered == before && mux == 0);
  puts("LED runtime cap passed: persisted user level, 0/off, mux bounded-frame "
       "order, restore and power-save");
  return 0;
}
