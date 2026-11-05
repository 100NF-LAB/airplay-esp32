#include "logo_delay.h"

uint32_t logo_delay_from_offset(int32_t offset_ms) {
  int64_t delay = offset_ms;
  if (delay < 0)
    delay = -delay;
  return delay > LOGO_DELAY_MAX_MS ? LOGO_DELAY_MAX_MS : (uint32_t)delay;
}

void logo_delay_clear(logo_delay_t *queue) {
  queue->head = queue->count = 0;
}

bool logo_delay_configure(logo_delay_t *queue, int32_t offset_ms) {
  uint32_t delay = logo_delay_from_offset(offset_ms);
  if (delay == queue->delay_ms)
    return false;
  logo_delay_clear(queue);
  queue->delay_ms = delay;
  return true;
}

void logo_delay_push(logo_delay_t *queue, uint64_t now_us, float energy,
                     float bass) {
  if (queue->count == LOGO_DELAY_FRAMES) {
    queue->head = (queue->head + 1) % LOGO_DELAY_FRAMES;
    --queue->count;
  }
  unsigned tail = (queue->head + queue->count) % LOGO_DELAY_FRAMES;
  queue->frames[tail] =
      (logo_frame_t){now_us + queue->delay_ms * 1000ULL, energy, bass};
  ++queue->count;
}

bool logo_delay_take(logo_delay_t *queue, uint64_t now_us,
                     logo_frame_t *frame) {
  bool found = false;
  while (queue->count && queue->frames[queue->head].due_us <= now_us) {
    *frame = queue->frames[queue->head];
    queue->head = (queue->head + 1) % LOGO_DELAY_FRAMES;
    --queue->count;
    found = true;
  }
  return found;
}
