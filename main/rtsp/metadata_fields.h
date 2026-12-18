#pragma once

#include <string.h>
#include "plist.h"
#include "playback_events.h"

/* Missing fields preserve a previous snapshot; present empty fields clear it.
 * Keep this separate from display metadata, whose zero-initialized strings
 * cannot distinguish those two cases. */
typedef struct {
  bool title;
  bool artist;
  bool album;
} rtsp_metadata_fields_t;

static inline void rtsp_metadata_copy(char *out, size_t capacity,
                                      const uint8_t *bytes, size_t length) {
  size_t input = 0, used = 0;
  if (!capacity)
    return;
  while (input < length && bytes[input]) {
    uint8_t first = bytes[input];
    size_t size = first < 0x80                     ? 1
                  : first >= 0xc2 && first <= 0xdf ? 2
                  : first >= 0xe0 && first <= 0xef ? 3
                  : first >= 0xf0 && first <= 0xf4 ? 4
                                                   : 0;
    bool valid = size && size <= length - input;
    for (size_t i = 1; valid && i < size; ++i)
      if ((bytes[input + i] & 0xc0) != 0x80)
        valid = false;
    if (valid && size == 3 &&
        ((first == 0xe0 && bytes[input + 1] < 0xa0) ||
         (first == 0xed && bytes[input + 1] >= 0xa0)))
      valid = false;
    if (valid && size == 4 &&
        ((first == 0xf0 && bytes[input + 1] < 0x90) ||
         (first == 0xf4 && bytes[input + 1] >= 0x90)))
      valid = false;
    if (!valid)
      size = 1;
    if (size >= capacity - used)
      break;
    if (valid)
      memcpy(out + used, bytes + input, size);
    else
      out[used] = '?';
    used += size;
    input += size;
  }
  out[used] = '\0';
}

#define DMAP_MAX_NESTING 8
static inline void rtsp_parse_dmap_metadata(const uint8_t *data, size_t length,
                                            playback_metadata_t *meta,
                                            rtsp_metadata_fields_t *fields,
                                            unsigned depth) {
  if (depth > DMAP_MAX_NESTING)
    return;
  size_t pos = 0;
  while (length - pos >= 8) {
    const uint8_t *tag = data + pos;
    uint32_t size = ((uint32_t)data[pos + 4] << 24) |
                    ((uint32_t)data[pos + 5] << 16) |
                    ((uint32_t)data[pos + 6] << 8) | data[pos + 7];
    pos += 8;
    /* Subtraction prevents hostile lengths from overflowing on ESP32. */
    if (size > length - pos)
      return;
    char *target = NULL;
    if (!memcmp(tag, "minm", 4)) {
      fields->title = true;
      target = meta->title;
    } else if (!memcmp(tag, "asar", 4)) {
      fields->artist = true;
      target = meta->artist;
    } else if (!memcmp(tag, "asal", 4)) {
      fields->album = true;
      target = meta->album;
    } else if (!memcmp(tag, "asgn", 4)) {
      target = meta->genre;
    } else if (!memcmp(tag, "mlit", 4) || !memcmp(tag, "cmst", 4) ||
               !memcmp(tag, "mdst", 4)) {
      rtsp_parse_dmap_metadata(data + pos, size, meta, fields, depth + 1);
    }
    if (target)
      rtsp_metadata_copy(target, METADATA_STRING_MAX, data + pos, size);
    pos += size;
  }
}

static inline void rtsp_parse_bplist_metadata(const uint8_t *data,
                                              size_t length,
                                              playback_metadata_t *meta,
                                              rtsp_metadata_fields_t *fields) {
  char text[METADATA_STRING_MAX];
  if (bplist_find_string(data, length, "itemName", text, sizeof(text))) {
    fields->title = true;
    rtsp_metadata_copy(meta->title, sizeof(meta->title), (const uint8_t *)text,
                       strlen(text));
  }
  if (bplist_find_string(data, length, "artistName", text, sizeof(text))) {
    fields->artist = true;
    rtsp_metadata_copy(meta->artist, sizeof(meta->artist),
                       (const uint8_t *)text, strlen(text));
  }
  if (bplist_find_string(data, length, "albumName", text, sizeof(text))) {
    fields->album = true;
    rtsp_metadata_copy(meta->album, sizeof(meta->album), (const uint8_t *)text,
                       strlen(text));
  }
}
