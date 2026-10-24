#pragma once

#include <stdbool.h>
#include <stdint.h>

/* The UART coordinator owns mode changes. Disabled by default so existing
 * boards retain their original audio gain path. All calls are nonblocking. */
typedef enum {
  BT_OUTPUT_SOFTWARE = 0,
  BT_OUTPUT_HOLD,
  BT_OUTPUT_PHYSICAL,
} bt_output_mode_t;

void bt_output_policy_enable(bool enabled);
bool bt_output_policy_enabled(void);
void bt_output_policy_set_mode(bt_output_mode_t mode);
bt_output_mode_t bt_output_policy_get_mode(void);

/* HOLD ramps the audio envelope to zero. After is_quiet becomes true, allow
 * the existing I2S DMA pipeline to drain (at least 50 ms at 44.1 kHz) before
 * sending a physical volume change. Only release PHYSICAL after confirmation;
 * fallback releases SOFTWARE. Never switch PHYSICAL directly from SOFTWARE. */
bool bt_output_policy_is_quiet(void);
void bt_output_policy_set_local_mute(bool muted);
bool bt_output_policy_local_muted(void);
void bt_output_policy_airplay_volume_changed(float db);
uint8_t bt_output_policy_airplay_to_avrcp(float db);

/* Audio task only: select its target, ramp each stereo frame, then publish
 * the applied envelope after each buffer. normal_q15 is the original AirPlay
 * software curve. A zero source volume always protects physical output too. */
int32_t bt_output_policy_get_q15(int32_t normal_q15);
int32_t bt_output_policy_ramp_q15(int32_t current, int32_t target);
void bt_output_policy_report_applied_q15(int32_t q15);
