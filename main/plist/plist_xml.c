// SPDX-FileCopyrightText: 2026 airplay-esp32 contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "base64.h"
#include "plist.h"

static void plist_append(plist_t *p, const char *str) {
  size_t len = strlen(str);
  if (p->size < p->capacity && len < p->capacity - p->size) {
    memcpy(p->buffer + p->size, str, len);
    p->size += len;
    p->buffer[p->size] = '\0';
  }
}

static const char *plist_entity(unsigned char byte) {
  switch (byte) {
  case '&':
    return "&amp;";
  case '<':
    return "&lt;";
  case '>':
    return "&gt;";
  case '"':
    return "&quot;";
  case '\'':
    return "&apos;";
  default:
    return NULL;
  }
}

static size_t plist_escaped_length(const char *text) {
  size_t length = 0;
  for (const unsigned char *at = (const unsigned char *)text; *at; ++at) {
    const char *entity = plist_entity(*at);
    size_t bytes = entity ? strlen(entity) : 1;
    if (bytes > SIZE_MAX - length)
      return SIZE_MAX;
    length += bytes;
  }
  return length;
}

/* Call only after reserving the complete entry. UTF-8 bytes pass unchanged;
 * XML metacharacters use entities in both dictionary keys and string text. */
static void plist_append_escaped(plist_t *p, const char *text) {
  for (const unsigned char *at = (const unsigned char *)text; *at; ++at) {
    const char *entity = plist_entity(*at);
    if (entity)
      plist_append(p, entity);
    else {
      p->buffer[p->size++] = (char)*at;
      p->buffer[p->size] = 0;
    }
  }
}

static void plist_entry(plist_t *p, const char *key, const char *open,
                        const char *value, const char *close,
                        bool escape_value) {
  if (!key || !value || p->size >= p->capacity)
    return;
  size_t lengths[] = {12, plist_escaped_length(key), strlen(open),
                      escape_value ? plist_escaped_length(value)
                                   : strlen(value),
                      strlen(close)};
  size_t needed = 0;
  for (size_t i = 0; i < sizeof(lengths) / sizeof(lengths[0]); ++i) {
    if (lengths[i] > SIZE_MAX - needed)
      return;
    needed += lengths[i];
  }
  if (needed >= p->capacity - p->size)
    return;
  plist_append(p, "<key>");
  plist_append_escaped(p, key);
  plist_append(p, "</key>\n");
  plist_append(p, open);
  if (escape_value)
    plist_append_escaped(p, value);
  else
    plist_append(p, value);
  plist_append(p, close);
}

void plist_init(plist_t *p, char *buffer, size_t capacity) {
  p->buffer = buffer;
  p->size = 0;
  p->capacity = capacity;
  if (capacity)
    p->buffer[0] = '\0';
}

void plist_begin(plist_t *p) {
  plist_append(p, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
  plist_append(p, "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
                  "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n");
  plist_append(p, "<plist version=\"1.0\">\n");
}

void plist_dict_begin(plist_t *p) {
  plist_append(p, "<dict>\n");
}

void plist_dict_string(plist_t *p, const char *key, const char *value) {
  plist_entry(p, key, "<string>", value, "</string>\n", true);
}

void plist_dict_int(plist_t *p, const char *key, int64_t value) {
  char text[32];
  snprintf(text, sizeof(text), "%" PRId64, value);
  plist_entry(p, key, "<integer>", text, "</integer>\n", false);
}

void plist_dict_uint(plist_t *p, const char *key, uint64_t value) {
  char text[32];
  snprintf(text, sizeof(text), "%" PRIu64, value);
  plist_entry(p, key, "<integer>", text, "</integer>\n", false);
}

void plist_dict_bool(plist_t *p, const char *key, bool value) {
  plist_entry(p, key, value ? "<true/>\n" : "<false/>\n", "", "", false);
}

void plist_dict_data(plist_t *p, const char *key, const uint8_t *data,
                     size_t len) {
  if (!key || !data || len > SIZE_MAX - 2 || (len + 2) / 3 > SIZE_MAX / 4 ||
      p->size >= p->capacity)
    return;
  size_t b64_len = base64_encoded_length(len);
  size_t remaining = p->capacity - p->size;
  size_t key_len = plist_escaped_length(key);
  if (key_len > remaining || b64_len > remaining - key_len ||
      remaining - key_len - b64_len < 50) {
    return;
  }

  plist_append(p, "<key>");
  plist_append_escaped(p, key);
  plist_append(p, "</key>\n<data>");

  int encoded =
      base64_encode(data, len, p->buffer + p->size, p->capacity - p->size);
  if (encoded < 0) {
    return;
  }
  p->size += (size_t)encoded;
  p->buffer[p->size] = '\0';

  plist_append(p, "</data>\n");
}

void plist_dict_data_hex(plist_t *p, const char *key, const uint8_t *data,
                         size_t len) {
  plist_dict_data(p, key, data, len);
}

void plist_dict_end(plist_t *p) {
  plist_append(p, "</dict>\n");
}

void plist_dict_array_begin(plist_t *p, const char *key) {
  plist_entry(p, key, "<array>\n", "", "", false);
}

void plist_array_begin(plist_t *p) {
  plist_append(p, "<array>\n");
}

void plist_array_end(plist_t *p) {
  plist_append(p, "</array>\n");
}

void plist_array_int(plist_t *p, int64_t value) {
  if (p->size >= p->capacity)
    return;
  size_t remaining = p->capacity - p->size;
  int len = snprintf(p->buffer + p->size, remaining,
                     "<integer>%" PRId64 "</integer>\n", value);
  if (len > 0 && (size_t)len < remaining) {
    p->size += (size_t)len;
  }
}

size_t plist_end(plist_t *p) {
  plist_append(p, "</plist>\n");
  return p->size;
}
