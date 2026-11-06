#include "button_gesture.h"

static bool emit(cube_button_gesture_t *s, unsigned gesture,
                 cube_button_event_t *event) {
  *event = (cube_button_event_t){gesture, s->snapshot.action[gesture]};
  s->waiting = s->second = false;
  return true;
}

bool cube_button_sample(cube_button_gesture_t *s, bool pressed, uint64_t ms,
                        const cube_button_mapping_t *mapping,
                        cube_button_event_t *event) {
  if (!s->initialized) {
    s->initialized = true;
    s->raw = pressed;
    s->raw_at = ms;
    return false;
  }
  if (s->raw != pressed) {
    s->raw = pressed;
    s->raw_at = ms;
  }
  if (!s->armed) {
    if (!s->raw && ms - s->raw_at >= 50)
      s->armed = true;
    return false;
  }
  /* Resolve an overdue first click before accepting an unrelated new press.
   * A second edge at the deadline belongs to the next gesture. */
  if (s->waiting && !s->pressed && ms - s->released_at >= 350 &&
      (!s->raw || s->raw_at - s->released_at >= 350))
    return emit(s, 0, event);
  if (s->raw != s->pressed && ms - s->raw_at >= 50) {
    s->pressed = s->raw;
    if (s->pressed) {
      s->second = s->waiting;
      if (!s->second)
        s->snapshot = *mapping;
      s->waiting = false;
      s->reset_warning = s->reset_fired = false;
      s->down_at = ms;
    } else if (!s->reset_fired) {
      uint64_t duration = s->raw_at - s->down_at;
      if (duration >= 10000) {
        s->reset_fired = true;
        *event = (cube_button_event_t){3, CUBE_BUTTON_FACTORY_RESET};
        return true;
      }
      bool recovery = s->reset_warning || duration >= 5000;
      s->reset_warning = false;
      if (recovery) {
        s->waiting = s->second = false;
        return false;
      }
      if (duration >= 2000)
        return emit(s, 2, event);
      if (s->second)
        return emit(s, 1, event);
      s->waiting = true;
      s->released_at = ms;
    }
  }
  /* A release edge before a deadline must not cross it during debounce. */
  if (s->pressed && s->raw && !s->reset_fired) {
    uint64_t duration = ms - s->down_at;
    if (duration >= 5000) {
      s->reset_warning = true;
      s->waiting = s->second = false;
    }
    if (duration >= 10000) {
      s->reset_fired = true;
      *event = (cube_button_event_t){3, CUBE_BUTTON_FACTORY_RESET};
      return true;
    }
  }
  return false;
}
