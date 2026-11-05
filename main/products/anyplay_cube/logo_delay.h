#pragma once

#include <stdbool.h>
#include <stdint.h>

#define LOGO_DELAY_MAX_MS 1000
#define LOGO_DELAY_FRAMES 64

typedef struct {
  uint64_t due_us;
  float energy, bass;
} logo_frame_t;

/* Caller serializes producer/consumer. At 30 Hz, 64 frames cover > 1 second. */
typedef struct {
  logo_frame_t frames[LOGO_DELAY_FRAMES];
  unsigned head, count;
  uint32_t delay_ms;
} logo_delay_t;

uint32_t logo_delay_from_offset(int32_t offset_ms);
bool logo_delay_configure(logo_delay_t *queue, int32_t offset_ms);
void logo_delay_clear(logo_delay_t *queue);
void logo_delay_push(logo_delay_t *queue, uint64_t now_us, float energy,
                     float bass);
/* Coalesce overdue frames to the latest; never render a future frame early. */
bool logo_delay_take(logo_delay_t *queue, uint64_t now_us, logo_frame_t *frame);
