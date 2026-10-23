#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <math.h>

/* Portable metadata clock. Each project keeps its own copy for independent
 * builds. Callers provide synchronization and monotonic milliseconds. */
#define MEDIA_TIME_UNKNOWN UINT32_MAX
typedef struct {
  uint32_t position_ms, duration_ms;
  uint64_t anchor_ms;
  bool playing;
} media_progress_t;
#define MEDIA_PROGRESS_INIT {MEDIA_TIME_UNKNOWN, MEDIA_TIME_UNKNOWN, 0, false}

static inline uint32_t media_progress_position(const media_progress_t *p,
                                               uint64_t now) {
  if (p->position_ms == MEDIA_TIME_UNKNOWN)
    return MEDIA_TIME_UNKNOWN;
  uint64_t value = p->position_ms;
  if (p->playing && now > p->anchor_ms)
    value += now - p->anchor_ms;
  if (p->duration_ms != MEDIA_TIME_UNKNOWN && value > p->duration_ms)
    value = p->duration_ms;
  return value >= MEDIA_TIME_UNKNOWN ? MEDIA_TIME_UNKNOWN - 1 : (uint32_t)value;
}
static inline void media_progress_set(media_progress_t *p, uint32_t position,
                                      uint32_t duration, uint64_t now) {
  p->position_ms = position;
  p->duration_ms = duration;
  p->anchor_ms = now;
}
static inline void media_progress_playing(media_progress_t *p, bool playing,
                                          uint64_t now) {
  if (p->playing == playing)
    return;
  p->position_ms = media_progress_position(p, now);
  p->anchor_ms = now;
  p->playing = playing;
}
static inline uint32_t media_progress_seconds(double seconds) {
  if (!isfinite(seconds) || seconds < 0 || seconds * 1000 >= MEDIA_TIME_UNKNOWN)
    return MEDIA_TIME_UNKNOWN;
  return (uint32_t)(seconds * 1000);
}
/* RAOP progress uses RTP sample timestamps, including uint32 wrap. Reject
 * backwards/out-of-track positions; a zero end means unknown duration. */
static inline bool media_progress_rtp(uint64_t start, uint64_t current,
                                      uint64_t end, uint32_t rate,
                                      uint32_t *position, uint32_t *duration) {
  if (!rate || (!start && !current && !end))
    return false;
  uint64_t elapsed, length;
  if (start <= UINT32_MAX && current <= UINT32_MAX && end <= UINT32_MAX) {
    elapsed = (uint32_t)((uint32_t)current - (uint32_t)start);
    length = (uint32_t)((uint32_t)end - (uint32_t)start);
  } else {
    if (current < start || (end && end < start))
      return false;
    elapsed = current - start;
    length = end ? end - start : 0;
  }
  if (elapsed > UINT32_MAX || length > UINT32_MAX || (end && elapsed > length))
    return false;
  uint64_t pos_ms = elapsed * 1000 / rate;
  uint64_t dur_ms = length * 1000 / rate;
  if (pos_ms >= MEDIA_TIME_UNKNOWN || (end && dur_ms >= MEDIA_TIME_UNKNOWN))
    return false;
  *position = (uint32_t)pos_ms;
  *duration = end ? (uint32_t)dur_ms : MEDIA_TIME_UNKNOWN;
  return true;
}
