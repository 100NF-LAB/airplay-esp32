#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "volume_protection.h"

int main(void) {
  /* Mode changes never raise an existing low volume, and preserve mute. */
  assert(dspbox_protect_mode_volume(0, 50) == 0);
  assert(dspbox_protect_mode_volume(8, 50) == 8);
  assert(dspbox_protect_mode_volume(32, 50) == 16);
  assert(dspbox_protect_mode_volume(32, 25) == 8);
  assert(dspbox_protect_mode_volume(32, 100) == 32);
  assert(dspbox_protect_mode_volume(32, 1) == 0);
  assert(dspbox_volume_limit_step(0) == dspbox_volume_limit_step(1));
  assert(dspbox_volume_limit_step(255) == 32);
  for (unsigned percent = 0; percent < 256; percent++) {
    for (unsigned volume = 0; volume <= 32; volume++) {
      uint8_t result = dspbox_protect_mode_volume(volume, percent);
      assert(result <= volume);
      assert(result <= dspbox_volume_limit_step(percent));
      assert(dspbox_protect_mode_volume(result, percent) == result);
    }
  }
  puts("DSPBOX mode-switch volume protection checks passed");
  return 0;
}
