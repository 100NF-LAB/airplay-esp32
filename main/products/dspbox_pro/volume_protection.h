#pragma once
#include <stdint.h>

/* Keep the BP1048 0..32 rounding and the existing persisted 1..100 scale. */
static inline uint8_t dspbox_volume_limit_step(uint8_t percent) {
  if (percent < 1)
    percent = 1;
  if (percent > 100)
    percent = 100;
  return (uint8_t)((percent * 32u + 50u) / 100u);
}

static inline uint8_t dspbox_protect_mode_volume(uint8_t volume,
                                                 uint8_t percent) {
  uint8_t maximum = dspbox_volume_limit_step(percent);
  return volume <= maximum ? volume : maximum;
}
