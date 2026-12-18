#include <assert.h>
#include <stdio.h>

#define taskENTER_CRITICAL portENTER_CRITICAL
#define taskEXIT_CRITICAL  portEXIT_CRITICAL
#include "../main/playback_events.c"

static unsigned aggregate_count, source_count, volume_count;
static void on_aggregate(playback_source_t source, playback_event_t event,
                         const playback_event_data_t *data, void *user_data) {
  (void)source;
  (void)user_data;
  if (event == PLAYBACK_EVENT_VOLUME) {
    assert(data && data->volume.volume_percent == 72);
    ++volume_count;
  }
  ++aggregate_count;
}

static void on_input(playback_source_t source, playback_event_t event,
                     const playback_event_data_t *data, void *user_data) {
  (void)user_data;
  if (source == PLAYBACK_SOURCE_AIRPLAY && event == PLAYBACK_EVENT_PLAYING)
    ++source_count;
  if (event == PLAYBACK_EVENT_VOLUME) {
    assert(data && data->volume.volume_percent == 72);
    ++volume_count;
  }
}

int main(void) {
  assert(playback_events_register(on_aggregate, NULL) == 0);
  assert(playback_events_register_per_source(on_input, NULL) == 0);
  playback_events_emit(PLAYBACK_SOURCE_BLUETOOTH, PLAYBACK_EVENT_PLAYING, NULL);
  assert(aggregate_count == 2 && !source_count);

  // BP1048 must select S/PDIF even while its own Bluetooth input is playing.
  playback_events_emit(PLAYBACK_SOURCE_AIRPLAY, PLAYBACK_EVENT_PLAYING, NULL);
  assert(aggregate_count == 2 && source_count == 1);
  playback_events_clear(PLAYBACK_SOURCE_BLUETOOTH);
  assert(aggregate_count == 2 && playback_events_any_playing());
  playback_events_clear(PLAYBACK_SOURCE_AIRPLAY);
  assert(aggregate_count == 3 && !playback_events_any_connected());

  playback_event_data_t volume = {.volume = {.volume_percent = 72}};
  playback_events_emit(PLAYBACK_SOURCE_BLUETOOTH, PLAYBACK_EVENT_VOLUME,
                       &volume);
  assert(volume_count == 2 && !playback_events_any_connected());
  puts("Playback: independent input takeover, aggregate state and idle volume "
       "passed");
  return 0;
}
