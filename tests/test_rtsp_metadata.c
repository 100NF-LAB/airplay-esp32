#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>

static size_t strlcpy(char *destination, const char *source, size_t capacity) {
  size_t length = strlen(source);
  if (capacity) {
    size_t count = length < capacity - 1 ? length : capacity - 1;
    memcpy(destination, source, count);
    destination[count] = 0;
  }
  return length;
}
#include "bplist_parser.c"
#include "metadata_fields.h"

static size_t dmap(uint8_t *out, const char *tag, const void *data,
                   size_t size) {
  memcpy(out, tag, 4);
  out[4] = (uint8_t)(size >> 24);
  out[5] = (uint8_t)(size >> 16);
  out[6] = (uint8_t)(size >> 8);
  out[7] = (uint8_t)size;
  if (size)
    memcpy(out + 8, data, size);
  return size + 8;
}

/* Small binary-plist dictionary fixture. Values and keys are ASCII strings;
 * parsing is the production bplist implementation, not a mocked finder. */
static size_t bplist(uint8_t *out, const char *title, const char *artist,
                     const char *album) {
  const char *keys[] = {"itemName", "artistName", "albumName"};
  const char *values[] = {title, artist, album};
  unsigned count = !!title + !!artist + !!album;
  uint8_t offsets[7];
  memcpy(out, "bplist00", 8);
  offsets[0] = 8;
  out[8] = (uint8_t)(0xd0 + count);
  size_t pos = 9 + 2 * count;
  unsigned index = 0;
  for (unsigned i = 0; i < 3; ++i) {
    if (!values[i])
      continue;
    out[9 + index] = (uint8_t)(index * 2 + 1);
    out[9 + count + index] = (uint8_t)(index * 2 + 2);
    size_t length = strlen(keys[i]);
    assert(length < 15);
    offsets[index * 2 + 1] = (uint8_t)pos;
    out[pos++] = (uint8_t)(0x50 + length);
    memcpy(out + pos, keys[i], length);
    pos += length;
    length = strlen(values[i]);
    assert(length < 15);
    offsets[index * 2 + 2] = (uint8_t)pos;
    out[pos++] = (uint8_t)(0x50 + length);
    memcpy(out + pos, values[i], length);
    pos += length;
    ++index;
  }
  size_t table = pos;
  unsigned objects = 1 + count * 2;
  memcpy(out + pos, offsets, objects);
  pos += objects;
  memset(out + pos, 0, 32);
  out[pos + 6] = out[pos + 7] = 1;
  out[pos + 15] = (uint8_t)objects;
  out[pos + 31] = (uint8_t)table;
  return pos + 32;
}

int main(void) {
  playback_metadata_t meta = {0};
  rtsp_metadata_fields_t fields = {0};
  uint8_t bytes[512], nested[512];

  /* No field is different from an explicit empty field. */
  rtsp_parse_dmap_metadata(NULL, 0, &meta, &fields, 0);
  assert(!fields.title && !fields.artist && !fields.album);
  size_t length = dmap(bytes, "minm", "", 0);
  rtsp_parse_dmap_metadata(bytes, length, &meta, &fields, 0);
  assert(fields.title && !meta.title[0] && !fields.artist && !fields.album);

  fields = (rtsp_metadata_fields_t){0};
  length = dmap(bytes, "minm", "Track", 5);
  length += dmap(bytes + length, "asar", "Artist", 6);
  length += dmap(bytes + length, "asal", "Album", 5);
  size_t nested_length = dmap(nested, "mlit", bytes, length);
  rtsp_parse_dmap_metadata(nested, nested_length, &meta, &fields, 0);
  assert(fields.title && fields.artist && fields.album);
  assert(!strcmp(meta.title, "Track") && !strcmp(meta.artist, "Artist") &&
         !strcmp(meta.album, "Album"));

  /* Sparse updates must not turn absent fields into empty updates. */
  fields = (rtsp_metadata_fields_t){0};
  length = dmap(bytes, "asar", "", 0);
  rtsp_parse_dmap_metadata(bytes, length, &meta, &fields, 0);
  assert(!fields.title && fields.artist && !fields.album);
  assert(!strcmp(meta.title, "Track") && !meta.artist[0]);

  /* Hostile lengths and truncated packets cannot mark nonexistent values. */
  fields = (rtsp_metadata_fields_t){0};
  memcpy(bytes, "minm\xff\xff\xff\xff", 8);
  rtsp_parse_dmap_metadata(bytes, 8, &meta, &fields, 0);
  assert(!fields.title);
  length = dmap(bytes, "minm", "Text", 4);
  rtsp_parse_dmap_metadata(bytes, length - 1, &meta, &fields, 0);
  assert(!fields.title);
  rtsp_parse_dmap_metadata(bytes, length, &meta, &fields, DMAP_MAX_NESTING + 1);
  assert(!fields.title);

  /* Complete UTF-8 codepoints fit; a trailing partial codepoint never leaks
   * into the strict JSON/UART metadata protocol. */
  uint8_t unicode[66];
  for (size_t i = 0; i < sizeof(unicode); i += 3) {
    unicode[i] = 0xe9;
    unicode[i + 1] = 0x9f;
    unicode[i + 2] = 0xb3;
  }
  length = dmap(bytes, "minm", unicode, sizeof(unicode));
  rtsp_parse_dmap_metadata(bytes, length, &meta, &fields, 0);
  assert(strlen(meta.title) == 63 && !memcmp(meta.title, unicode, 63));
  char short_text[3];
  rtsp_metadata_copy(short_text, sizeof(short_text), unicode, 3);
  assert(!short_text[0]);
  const uint8_t invalid[] = {0xc0, 0xaf, 'A'};
  rtsp_metadata_copy(meta.title, sizeof(meta.title), invalid, sizeof(invalid));
  assert(!strcmp(meta.title, "??A"));

  /* AirPlay 2 has the same absent/empty semantics as DMAP, including a
   * dictionary with no textual metadata at all. */
  fields = (rtsp_metadata_fields_t){0};
  length = bplist(bytes, NULL, NULL, NULL);
  rtsp_parse_bplist_metadata(bytes, length, &meta, &fields);
  assert(!fields.title && !fields.artist && !fields.album);
  length = bplist(bytes, "", NULL, "Album B");
  rtsp_parse_bplist_metadata(bytes, length, &meta, &fields);
  assert(fields.title && !meta.title[0] && !fields.artist && fields.album);
  assert(!strcmp(meta.album, "Album B"));
  fields = (rtsp_metadata_fields_t){0};
  length = bplist(bytes, "Track C", "Singer", NULL);
  rtsp_parse_bplist_metadata(bytes, length, &meta, &fields);
  assert(fields.title && fields.artist && !fields.album);
  assert(!strcmp(meta.title, "Track C") && !strcmp(meta.artist, "Singer"));

  puts("RTSP metadata: absent/empty fields, DMAP/bplist, malformed input and "
       "UTF-8 boundaries passed");
  return 0;
}
