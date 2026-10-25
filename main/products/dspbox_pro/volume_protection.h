#pragma once
#include <stdint.h>
#include <stdbool.h>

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

/* Runtime night enforcement is independent of the mode-switch ceiling.
 * Normal ongoing playback fades down two hardware steps per 100 ms poll.
 * An explicit mute or an input change keeps the strict protection behavior. */
static inline uint8_t dspbox_night_poll_target(uint8_t current,
                                               uint8_t night_maximum,
                                               bool mode_changed,
                                               uint8_t mode_percent) {
  uint8_t target = current < night_maximum ? current : night_maximum;
  if (mode_changed)
    return dspbox_protect_mode_volume(target, mode_percent);
  if (!target || current <= target)
    return target;
  return current - target > 2 ? current - 2 : target;
}
