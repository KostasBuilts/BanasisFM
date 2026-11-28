// Small text helpers with no Arduino dependency, so they can be unit tested on
// the PC with `pio test -e native`.
#pragma once

#include <stddef.h>
#include <string.h>

// Copies a track tag into dst. Line breaks become spaces (every reply is one
// line), and a too-long tag is cut before a whole letter, never in the middle
// of a multi-byte UTF-8 letter (Greek letters are 2 bytes each).
inline void copyTag(char *dst, size_t size, const char *src) {
  size_t n = strlcpy(dst, src, size);
  if (n >= size) {
    n = size - 1;
    while (n > 0 && (static_cast<unsigned char>(src[n]) & 0xC0) == 0x80) n--;
    dst[n] = '\0';
  }
  for (char *p = dst; *p; p++) {
    if (*p == '\n' || *p == '\r') *p = ' ';
  }
}
