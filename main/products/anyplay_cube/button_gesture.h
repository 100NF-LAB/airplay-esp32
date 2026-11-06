#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
  CUBE_BUTTON_NONE,
  CUBE_BUTTON_MUTE,
  CUBE_BUTTON_PLAY_PAUSE,
  CUBE_BUTTON_NEXT,
  CUBE_BUTTON_PREV,
  CUBE_BUTTON_VOLUME_UP,
  CUBE_BUTTON_VOLUME_DOWN,
  CUBE_BUTTON_LIGHTS,
  CUBE_BUTTON_RECONNECT,
  CUBE_BUTTON_DISCONNECT,
  CUBE_BUTTON_KEEP_AWAKE,
  CUBE_BUTTON_RESTART,
  CUBE_BUTTON_ACTION_COUNT
} cube_button_action_t;
typedef struct {
  uint8_t action[3];
} cube_button_mapping_t;
typedef struct {
  uint8_t gesture, action;
} cube_button_event_t;
typedef struct {
  bool initialized, armed, raw, pressed, waiting, second;
  bool reset_warning, reset_fired;
  uint64_t raw_at, down_at, released_at;
  cube_button_mapping_t snapshot;
} cube_button_gesture_t;

/* Fixed physical recovery gesture, never an assignable mapping/blob value. */
#define CUBE_BUTTON_FACTORY_RESET 255

#define CUBE_BUTTON_DEFAULT_MAPPING                               \
  {                                                               \
    {                                                             \
      CUBE_BUTTON_MUTE, CUBE_BUTTON_LIGHTS, CUBE_BUTTON_RECONNECT \
    }                                                             \
  }
/* pressed is the electrical active-low input normalized to true. One caller,
 * monotonic milliseconds. Returns at most one event per sample. */
bool cube_button_sample(cube_button_gesture_t *state, bool pressed, uint64_t ms,
                        const cube_button_mapping_t *mapping,
                        cube_button_event_t *event);
