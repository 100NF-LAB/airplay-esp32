#include <assert.h>
#include <stdio.h>
#include "../main/products/anyplay_cube/button_gesture.c"
static cube_button_gesture_t state;
static cube_button_mapping_t mapping = CUBE_BUTTON_DEFAULT_MAPPING;
static cube_button_event_t event;
static bool sample(bool down, uint64_t ms) {
  return cube_button_sample(&state, down, ms, &mapping, &event);
}
static void reset(void) {
  state = (cube_button_gesture_t){0};
  mapping = (cube_button_mapping_t)CUBE_BUTTON_DEFAULT_MAPPING;
  assert(!sample(false, 0));
  assert(!sample(false, 50));
}
static void press(uint64_t ms) {
  assert(!sample(true, ms));
  assert(!sample(true, ms + 50));
}
static void release(uint64_t ms) {
  assert(!sample(false, ms));
  assert(!sample(false, ms + 50));
}
int main(void) {
  reset();
  press(100);
  release(200);
  assert(!sample(false, 599));
  assert(sample(false, 600));
  assert(event.gesture == 0 && event.action == CUBE_BUTTON_MUTE);
  assert(!sample(false, 1000));
  reset();
  press(100);
  release(200);
  press(300);
  assert(!sample(false, 400));
  assert(sample(false, 450) && event.gesture == 1 &&
         event.action == CUBE_BUTTON_LIGHTS);
  press(500);
  release(600);
  assert(sample(false, 1000) &&
         event.gesture == 0); /* Third click starts a new gesture. */
  reset();
  press(100);
  assert(!sample(true, 3149));
  assert(!sample(true, 3150));
  assert(!sample(true, 9000));
  release(9100);
  assert(!sample(false, 10000));
  reset();
  press(100);
  release(200);
  press(300);
  assert(!sample(true, 3350));
  assert(!sample(false, 3400));
  assert(sample(false, 3450) && event.gesture == 2);
  assert(!sample(false, 4000));
  reset();
  assert(!sample(true, 100));
  assert(!sample(false, 120));
  assert(!sample(true, 140));
  assert(!sample(false, 160));
  assert(!sample(false, 1000)); /* Bounce never reaches 50 ms. */
  state = (cube_button_gesture_t){0};
  assert(!sample(true, 0));
  assert(!sample(true, 4000));
  release(4100);
  assert(!sample(false, 6000));
  press(6100);
  release(6200);
  assert(sample(false, 6600));
  reset();
  press(100);
  mapping.action[0] = CUBE_BUTTON_RESTART;
  release(200);
  assert(sample(false, 600) && event.action == CUBE_BUTTON_MUTE);
  press(700);
  release(800);
  assert(sample(false, 1200) && event.action == CUBE_BUTTON_RESTART);
  reset();
  press(100);
  release(200);
  mapping.action[1] = CUBE_BUTTON_RESTART;
  press(300);
  assert(!sample(false, 400));
  assert(sample(false, 450) && event.action == CUBE_BUTTON_LIGHTS);
  reset();
  press(100);
  release(200);
  assert(!sample(true, 599));
  assert(!sample(true, 600));
  assert(!sample(true, 649));
  assert(!sample(false, 700));
  assert(sample(false, 750) && event.gesture == 1);
  reset();
  press(100);
  release(200);
  assert(sample(true, 600) && event.gesture == 0);
  assert(!sample(true, 650));
  release(700);
  assert(sample(false, 1100) && event.gesture == 0);
  /* Exact physical-release boundaries exclude the 50 ms release debounce. */
  const unsigned durations[] = {1999, 2000, 4999, 5000, 9999, 10000};
  for (unsigned i = 0; i < 6; ++i) {
    reset();
    press(100);
    unsigned at = 150 + durations[i];
    assert(!sample(false, at));
    bool emitted = sample(false, at + 50);
    if (durations[i] >= 10000) {
      assert(emitted && event.action == CUBE_BUTTON_FACTORY_RESET);
    } else if (durations[i] >= 5000) {
      assert(!emitted && !state.reset_warning);
    } else if (durations[i] >= 2000) {
      assert(emitted && event.gesture == 2);
    } else {
      assert(!emitted && sample(false, at + 400) && event.gesture == 0);
    }
  }
  reset();
  press(100);
  assert(!sample(true, 5149) && !state.reset_warning);
  assert(!sample(true, 5150) && state.reset_warning);
  mapping.action[2] = CUBE_BUTTON_RESTART;
  assert(!sample(true, 10149));
  assert(sample(true, 10150) && event.action == CUBE_BUTTON_FACTORY_RESET);
  assert(!sample(true, 50000));
  release(50100);
  assert(!sample(false, 51000));
  reset();
  press(100);
  assert(!sample(true, 2500));
  mapping.action[2] = CUBE_BUTTON_RESTART;
  assert(!sample(false, 2600));
  assert(sample(false, 2650) && event.action == CUBE_BUTTON_RECONNECT);
  reset();
  press(100);
  assert(!sample(true, 5150));
  assert(!sample(false, 6000));
  assert(
      state.reset_warning); /* Bounce/unstable release retains the warning. */
  assert(!sample(false, 6050) && !state.reset_warning);
  puts("Cube gesture: debounce, startup release, exact deadlines, held second "
       "click, triple click and mapping snapshots passed");
  return 0;
}
