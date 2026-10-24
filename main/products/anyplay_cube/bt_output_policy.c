#include "bt_output_policy.h"

static bool enabled;
static bool local_mute;
static bool airplay_mute;
static int mode = BT_OUTPUT_SOFTWARE;
static int32_t applied_q15;

void bt_output_policy_enable(bool value) {
  /* Set the starting mode before exposing an enabled policy. */
  __atomic_store_n(&mode, BT_OUTPUT_SOFTWARE, __ATOMIC_RELAXED);
  __atomic_store_n(&enabled, value, __ATOMIC_RELEASE);
}

bool bt_output_policy_enabled(void) {
  return __atomic_load_n(&enabled, __ATOMIC_ACQUIRE);
}

void bt_output_policy_set_mode(bt_output_mode_t value) {
  if (value < BT_OUTPUT_SOFTWARE || value > BT_OUTPUT_PHYSICAL) {
    value = BT_OUTPUT_SOFTWARE;
  }
  __atomic_store_n(&mode, value, __ATOMIC_RELEASE);
}

bt_output_mode_t bt_output_policy_get_mode(void) {
  return (bt_output_mode_t)__atomic_load_n(&mode, __ATOMIC_ACQUIRE);
}

bool bt_output_policy_is_quiet(void) {
  return !bt_output_policy_enabled() ||
         (bt_output_policy_get_mode() == BT_OUTPUT_HOLD &&
          __atomic_load_n(&applied_q15, __ATOMIC_ACQUIRE) == 0);
}

void bt_output_policy_set_local_mute(bool muted) {
  __atomic_store_n(&local_mute, muted, __ATOMIC_RELEASE);
}

bool bt_output_policy_local_muted(void) {
  return __atomic_load_n(&local_mute, __ATOMIC_ACQUIRE);
}

void bt_output_policy_airplay_volume_changed(float db) {
  /* Treat NaN as mute too. -144 is the AirPlay explicit mute sentinel;
   * the existing software path also maps every value <= -30 to silence. */
  __atomic_store_n(&airplay_mute, !(db > -30.0f), __ATOMIC_RELEASE);
}

uint8_t bt_output_policy_airplay_to_avrcp(float db) {
  if (!(db > -30.0f)) {
    return 0;
  }
  if (db >= 0.0f) {
    return 127;
  }
  return (uint8_t)((((db + 30.0f) * 127.0f) / 30.0f) + 0.5f);
}

int32_t bt_output_policy_get_q15(int32_t normal_q15) {
  if (normal_q15 < 0) {
    normal_q15 = 0;
  } else if (normal_q15 > 32768) {
    normal_q15 = 32768;
  }
  if (!bt_output_policy_enabled()) {
    return normal_q15;
  }
  bt_output_mode_t current_mode = bt_output_policy_get_mode();
  if (current_mode == BT_OUTPUT_HOLD || bt_output_policy_local_muted() ||
      __atomic_load_n(&airplay_mute, __ATOMIC_ACQUIRE) || normal_q15 == 0) {
    return 0;
  }
  return current_mode == BT_OUTPUT_PHYSICAL ? 32768 : normal_q15;
}

int32_t bt_output_policy_ramp_q15(int32_t current, int32_t target) {
  if (current == target) {
    return current;
  }
  int32_t diff = target - current;
  int32_t step = diff / 256;
  if (step == 0) {
    step = diff > 0 ? 1 : -1;
  }
  return current + step;
}

void bt_output_policy_report_applied_q15(int32_t q15) {
  __atomic_store_n(&applied_q15, q15, __ATOMIC_RELEASE);
}
