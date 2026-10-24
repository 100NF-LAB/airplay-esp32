#include "gbk_utf8.h"

#include <string.h>

#include "gbk_uni_table.inc"

static size_t utf8_encode(uint32_t cp, char *out, size_t avail) {
  if (cp <= 0x7F) {
    if (avail < 1) {
      return 0;
    }
    out[0] = (char)cp;
    return 1;
  }
  if (cp <= 0x7FF) {
    if (avail < 2) {
      return 0;
    }
    out[0] = (char)(0xC0 | (cp >> 6));
    out[1] = (char)(0x80 | (cp & 0x3F));
    return 2;
  }
  if (cp <= 0xFFFF) {
    if (avail < 3) {
      return 0;
    }
    out[0] = (char)(0xE0 | (cp >> 12));
    out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
  }
  return 0;
}

size_t gbk_to_utf8(const uint8_t *src, size_t src_len, char *dst,
                   size_t dst_len) {
  if (!src || !dst || dst_len == 0) {
    return 0;
  }
  if (src_len == 0) {
    src_len = strlen((const char *)src);
  }
  size_t o = 0;
  for (size_t i = 0; i < src_len && o + 1 < dst_len;) {
    uint8_t b = src[i];
    if (b < 0x80) {
      if (b == 0) {
        break;
      }
      dst[o++] = (char)b;
      i++;
      continue;
    }
    if (i + 1 >= src_len) {
      break;
    }
    uint8_t b2 = src[i + 1];
    uint16_t uni = 0;
    if (b >= 0xA1 && b <= 0xF7 && b2 >= 0xA1 && b2 <= 0xFE) {
      uni = s_gbk_uni[b - 0xA1][b2 - 0xA1];
    }
    i += 2;
    if (uni == 0) {
      continue; // skip unmapped
    }
    size_t n = utf8_encode(uni, dst + o, dst_len - 1 - o);
    if (n == 0) {
      break;
    }
    o += n;
  }
  dst[o] = '\0';
  return o;
}
