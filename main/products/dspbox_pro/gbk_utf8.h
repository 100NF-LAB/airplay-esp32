#pragma once

#include <stddef.h>
#include <stdint.h>

/**
 * Convert a GBK (GB2312 area) string to UTF-8.
 * @param src   GBK bytes (not necessarily NUL-terminated if src_len given)
 * @param src_len Number of bytes in src; if 0, treat src as NUL-terminated
 * @param dst   UTF-8 output buffer
 * @param dst_len Size of dst including NUL
 * @return Number of UTF-8 bytes written (excluding NUL), or 0 on empty/invalid
 */
size_t gbk_to_utf8(const uint8_t *src, size_t src_len, char *dst,
                   size_t dst_len);
