#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include "../main/products/anyplay_cube/logo_delay.c"

int main(void) {
  logo_delay_t queue = {0};
  logo_frame_t frame;
  assert(logo_delay_from_offset(-250) == 250);
  assert(logo_delay_from_offset(250) == 250);
  assert(logo_delay_from_offset(INT32_MIN) == LOGO_DELAY_MAX_MS);
  assert(logo_delay_from_offset(INT32_MAX) == LOGO_DELAY_MAX_MS);
  assert(logo_delay_configure(&queue, -250));
  logo_delay_push(&queue, 1000000, .8f, .4f);
  logo_delay_push(&queue, 1034000, 0, 0); /* Silence must also be delayed. */
  assert(!logo_delay_take(&queue, 1249999, &frame));
  assert(logo_delay_take(&queue, 1250000, &frame));
  assert(frame.energy == .8f && frame.bass == .4f);
  assert(!logo_delay_configure(&queue, 250)); /* Same magnitude keeps frames. */
  assert(!logo_delay_take(&queue, 1283999, &frame));
  assert(logo_delay_take(&queue, 1284000, &frame));
  assert(frame.energy == 0 && frame.bass == 0);

  logo_delay_push(&queue, 2000000, .1f, .2f);
  logo_delay_push(&queue, 2034000, .3f, .5f);
  logo_delay_push(&queue, 2068000, .7f, .9f);
  assert(logo_delay_take(&queue, 2290000, &frame));
  assert(frame.energy == .3f && queue.count == 1); /* Catch up to latest due. */
  assert(!logo_delay_take(&queue, 2317999, &frame));
  assert(logo_delay_configure(&queue, -1000));
  assert(
      !logo_delay_take(&queue, 9999999, &frame)); /* Old offset is discarded. */

  for (unsigned i = 0; i < 31; ++i)
    logo_delay_push(&queue, 10000000 + i * 33334, (float)i, .2f);
  assert(queue.count == 31); /* Full maximum-delay window at 30 Hz. */
  assert(!logo_delay_take(&queue, 10999999, &frame));
  assert(logo_delay_take(&queue, 11000000, &frame) && frame.energy == 0);
  assert(logo_delay_take(&queue, 12000020, &frame) && frame.energy == 30);
  assert(queue.count == 0);

  for (unsigned i = 0; i < LOGO_DELAY_FRAMES + 4; ++i)
    logo_delay_push(&queue, 20000000 + i * 10000, (float)i, .6f);
  assert(queue.count == LOGO_DELAY_FRAMES);
  assert(!logo_delay_take(&queue, 21039999, &frame));
  assert(logo_delay_take(&queue, 21040000, &frame) && frame.energy == 4);
  logo_delay_clear(&queue); /* Playback/mode reset leaves no stale frames. */
  assert(!logo_delay_take(&queue, 99999999, &frame));
  assert(logo_delay_configure(&queue, 0));
  logo_delay_push(&queue, 30000000, .5f, .2f);
  assert(logo_delay_take(&queue, 30000000, &frame));
  assert(frame.energy == .5f && frame.bass == .2f);
  puts("LOGO absolute offset, deadlines, silence, resets and bounded queue "
       "passed");
  return 0;
}
