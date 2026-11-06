#pragma once
#include <stdbool.h>
typedef int audio_stream_type_t;
static inline bool audio_stream_uses_buffer(audio_stream_type_t type) {
  return type == 103;
}
