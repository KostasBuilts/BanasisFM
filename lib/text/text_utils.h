// Small text helpers with no Arduino dependency, so they can be unit tested on
// the PC with `pio test -e native`.
#pragma once

#include <stddef.h>
#include <stdio.h>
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

// True if version `a` is newer than `b`. Both are "x.y.z" (an optional leading 'v' is
// allowed). Anything else counts as not newer, so a broken version.json never updates.
inline bool semverNewer(const char *a, const char *b) {
  unsigned x[3], y[3];
  char end;
  if (*a == 'v') a++;
  if (*b == 'v') b++;
  if (sscanf(a, "%u.%u.%u%c", &x[0], &x[1], &x[2], &end) != 3) return false;
  if (sscanf(b, "%u.%u.%u%c", &y[0], &y[1], &y[2], &end) != 3) return false;
  for (int i = 0; i < 3; i++) {
    if (x[i] != y[i]) return x[i] > y[i];
  }
  return false;
}
