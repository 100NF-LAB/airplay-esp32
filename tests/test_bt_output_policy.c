#include <assert.h>
#include <stdint.h>
#include <stdio.h>

/* Exercise the production policy with a single-thread host scheduler. These
 * shims only replace GCC atomic builtins for the Windows TinyCC host compiler;
 * target builds use the real acquire/release operations in the same source. */
#define __atomic_load_n(pointer, order) (*(pointer))
#define __atomic_store_n(pointer, value, order) (*(pointer) = (value))
#include "../main/products/anyplay_cube/bt_output_policy.c"

static void test_mapping(void) {
  assert(bt_output_policy_airplay_to_avrcp(-144.0f) == 0);
  assert(bt_output_policy_airplay_to_avrcp(-30.0f) == 0);
  assert(bt_output_policy_airplay_to_avrcp(-15.0f) == 64);
  assert(bt_output_policy_airplay_to_avrcp(0.0f) == 127);
  assert(bt_output_policy_airplay_to_avrcp(10.0f) == 127);
  int previous = -1;
  for (int i = -3000; i <= 0; ++i) {
    int mapped = bt_output_policy_airplay_to_avrcp((float)i / 100.0f);
    assert(mapped >= previous && mapped <= 127);
    previous = mapped;
  }
}

static void test_fallback_and_mute(void) {
  bt_output_policy_enable(false);
  bt_output_policy_set_mode(BT_OUTPUT_PHYSICAL);
  bt_output_policy_set_local_mute(true);
  assert(bt_output_policy_get_q15(8192) == 8192); // Other boards unchanged.

  bt_output_policy_enable(true);
  bt_output_policy_set_local_mute(false);
  bt_output_policy_airplay_volume_changed(-15.0f);
  assert(bt_output_policy_get_mode() == BT_OUTPUT_SOFTWARE);
  assert(bt_output_policy_get_q15(8192) == 8192);
  bt_output_policy_set_mode(BT_OUTPUT_PHYSICAL);
  assert(bt_output_policy_get_q15(8192) == 32768);
  bt_output_policy_set_local_mute(true);
  assert(bt_output_policy_get_q15(8192) == 0);
  bt_output_policy_set_local_mute(false);
  bt_output_policy_airplay_volume_changed(-144.0f);
  assert(bt_output_policy_get_q15(8192) == 0);
  bt_output_policy_airplay_volume_changed(-30.0f);
  assert(bt_output_policy_get_q15(8192) == 0);
  bt_output_policy_airplay_volume_changed(-15.0f);
  assert(bt_output_policy_get_q15(0) == 0); // Retain independent source mute.
  bt_output_policy_set_mode(BT_OUTPUT_SOFTWARE); // AVRCP failure/old peer.
  assert(bt_output_policy_get_q15(8192) == 8192);
}

static void test_quiet_handover(void) {
  bt_output_policy_enable(true);
  bt_output_policy_report_applied_q15(32768);
  bt_output_policy_set_mode(BT_OUTPUT_HOLD);
  assert(bt_output_policy_get_q15(8192) == 0);
  assert(!bt_output_policy_is_quiet());
  int32_t envelope = 32768;
  unsigned frames = 0;
  while (envelope != 0 && frames < 4410) {
    int32_t next = bt_output_policy_ramp_q15(envelope, 0);
    assert(next >= 0 && next < envelope);
    envelope = next;
    bt_output_policy_report_applied_q15(envelope);
    ++frames;
  }
  assert(envelope == 0 && frames > 1000 && frames < 2205);
  assert(bt_output_policy_is_quiet());
  bt_output_policy_set_mode(BT_OUTPUT_PHYSICAL); // After SET confirmation.
  assert(!bt_output_policy_is_quiet());
  for (unsigned i = 0; i < 2205; ++i) {
    int32_t next = bt_output_policy_ramp_q15(envelope, 32768);
    assert(next >= envelope && next <= 32768);
    envelope = next;
  }
  assert(envelope == 32768);

  bt_output_policy_report_applied_q15(32768);
  bt_output_policy_set_mode(BT_OUTPUT_HOLD); // Synchronization disabled.
  assert(!bt_output_policy_is_quiet());
  bt_output_policy_report_applied_q15(0);
  assert(bt_output_policy_is_quiet());
  bt_output_policy_set_mode(BT_OUTPUT_SOFTWARE);
  assert(bt_output_policy_get_q15(8192) == 8192);
}

int main(void) {
  test_mapping();
  test_fallback_and_mute();
  test_quiet_handover();
  puts("Bluetooth output policy tests passed");
  return 0;
}
