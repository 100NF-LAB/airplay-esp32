#include "usb_output_policy.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t descriptors[256];
static size_t count;
static void append(const uint8_t *data, size_t size) {
  memcpy(descriptors + count, data, size);
  count += size;
  descriptors[2] = count & 0xff;
  descriptors[3] = count >> 8;
}
static void begin(void) {
  const uint8_t config[] = {9, 2, 0, 0, 2, 1, 0, 0x80, 50};
  const uint8_t control[] = {9, 4,    0, 0, 0, 1, 1, 0, 0,
                             9, 0x24, 1, 0, 1, 9, 0, 1, 1};
  const uint8_t idle[] = {9, 4, 1, 0, 0, 1, 2, 0, 0};
  count = 0;
  append(config, sizeof(config));
  append(control, sizeof(control));
  append(idle, sizeof(idle));
}
static void alternate(uint8_t alt, uint32_t rate, uint8_t attributes) {
  uint8_t bytes[] = {9,
                     4,
                     1,
                     alt,
                     1,
                     1,
                     2,
                     0,
                     0,
                     7,
                     0x24,
                     1,
                     1,
                     1,
                     1,
                     0,
                     11,
                     0x24,
                     2,
                     1,
                     2,
                     2,
                     16,
                     1,
                     rate & 0xff,
                     (rate >> 8) & 0xff,
                     rate >> 16,
                     9,
                     5,
                     1,
                     attributes,
                     192,
                     0,
                     1,
                     0,
                     0,
                     7,
                     0x25,
                     1,
                     1,
                     0,
                     0,
                     0};
  append(bytes, sizeof(bytes));
}
int main(void) {
  usb_pcm_format_t format;
  begin();
  alternate(1, 48000, 0x09); /* adaptive */
  assert(usb_pcm_select(descriptors, count, 1, &format));
  assert(format.sample_rate == 48000 && format.alternate == 1);
  alternate(2, 44100, 0x0d); /* synchronous, preferred */
  assert(usb_pcm_select(descriptors, count, 1, &format));
  assert(format.sample_rate == 44100 && format.alternate == 2);
  assert(!usb_pcm_select(descriptors, count, 2, &format));
  assert(!usb_pcm_select(descriptors, count - 1, 1, &format));
  descriptors[21] = 0;
  descriptors[22] = 2; /* UAC2 */
  assert(!usb_pcm_select(descriptors, count, 1, &format));
  begin();
  alternate(1, 44100, 0x05); /* async */
  assert(!usb_pcm_select(descriptors, count, 1, &format));
  alternate(2, 44100, 0x09);
  /* Driver chooses first matching format, so a later safe alt cannot rescue it.
   */
  assert(!usb_pcm_select(descriptors, count, 1, &format));
  alternate(3, 48000, 0x09);
  assert(usb_pcm_select(descriptors, count, 1, &format));
  assert(format.sample_rate == 48000);
  begin();
  alternate(1, 44100, 0x09);
  size_t endpoint = 36 + 9 + 7 + 11;
  descriptors[endpoint + 4] = 180;
  assert(usb_pcm_select(descriptors, count, 1, &format));
  descriptors[endpoint + 4] = 176;
  assert(!usb_pcm_select(descriptors, count, 1, &format));
  descriptors[endpoint + 4] = 192;
  descriptors[endpoint + 8] = 0x81; /* explicit feedback association */
  assert(!usb_pcm_select(descriptors, count, 1, &format));
  begin();
  alternate(1, 44100, 0x09);
  descriptors[36 + 9 + 7 + 4] = 1; /* mono */
  assert(!usb_pcm_select(descriptors, count, 1, &format));
  begin();
  alternate(1, 44100, 0x09);
  descriptors[36 + 5] = 9; /* hub interface */
  assert(!usb_pcm_select(descriptors, count, 1, &format));
  begin();
  alternate(1, 44100, 0x09);
  descriptors[36] = 0; /* malformed zero-length descriptor cannot loop */
  assert(!usb_pcm_select(descriptors, count, 1, &format));

  begin();
  alternate(1, 44100, 0x09);
  descriptors[endpoint + 6] = 2; /* Driver subset requires one USB frame. */
  assert(!usb_pcm_select(descriptors, count, 1, &format));

  begin();
  alternate(1, 44100, 0x09);
  descriptors[36 + 9 + 2] = 99; /* missing AS_GENERAL */
  assert(!usb_pcm_select(descriptors, count, 1, &format));
  alternate(2, 44100, 0x09);
  assert(!usb_pcm_select(descriptors, count, 1, &format));

  output_route_policy_t stalled = {0};
  output_route_policy_step(&stalled, true, false, false, 0);
  output_route_policy_step(&stalled, true, false, false, 500);
  assert(stalled.phase == ROUTE_STOP_OLD && !stalled.target_usb);
  output_route_policy_step(&stalled, true, false, true, 510);
  output_route_policy_step(&stalled, true, false, true, 630);
  assert(!stalled.usb && !stalled.transitioning);

  output_route_policy_t p = {0};
  assert(!output_route_policy_step(&p, false, false, true, 0));
  assert(!output_route_policy_step(&p, true, false, false, 10));
  assert(p.transitioning && !p.usb && p.phase == ROUTE_FADE_OUT);
  output_route_policy_step(&p, true, false, true, 200);
  assert(p.phase == ROUTE_FADE_OUT); /* Stop cannot precede actual zero gain. */
  output_route_policy_step(&p, true, true, false, 210);
  assert(p.phase == ROUTE_STOP_OLD && !p.usb);
  output_route_policy_step(&p, true, true, true, 220);
  assert(!output_route_policy_step(&p, true, true, true, 339));
  assert(output_route_policy_step(&p, true, true, true, 340));
  assert(p.usb && !p.transitioning);
  output_route_policy_step(&p, false, false, false, 400);
  assert(p.usb && p.phase == ROUTE_FADE_OUT);
  output_route_policy_step(&p, false, true, false, 410);
  assert(p.usb && p.phase == ROUTE_STOP_OLD);
  output_route_policy_step(&p, false, true, false, 4000);
  assert(p.usb && p.transitioning); /* Stop timeout cannot enable BT. */
  output_route_policy_step(&p, false, true, true, 4010);
  assert(output_route_policy_step(&p, false, true, true, 4130));
  assert(!p.usb && !p.transitioning);
  output_route_policy_step(&p, true, true, false, 4200);
  output_route_policy_step(&p, true, true, false, 7200);
  assert(!p.usb && !p.transitioning && p.retry_ms == 37200);
  output_route_policy_step(&p, true, true, true, 8000);
  assert(!p.transitioning);
  output_route_policy_step(&p, true, false, true, 37200);
  assert(p.transitioning);
  output_route_policy_step(&p, false, false, true, 37210);
  assert(!p.transitioning && !p.usb); /* Unplug during fade cancels safely. */
  puts("USB output policy passed: formats, intervals, first-alt selection, "
       "fade, confirmed stop, drain, unplug and backoff");
  return 0;
}
