// Small text helpers with no Arduino dependency, so they can be unit tested on
// the PC with `pio test -e native`.
#pragma once

#include <stddef.h>
#include <string.h>

// Joins incoming BLE writes into text lines. Bytes are kept until '\n' or '\r'
// arrives, so a command split across several writes still arrives whole.
// Each finished line is trimmed of spaces and tabs and passed to onLine if it
// is not empty. A line that does not fit in N-1 bytes is dropped whole, so a
// cut-off command never runs.
template <size_t N>
class LineBuffer {
 public:
  template <typename F>
  void feed(const char *data, size_t len, F onLine) {
    for (size_t i = 0; i < len; i++) {
      char c = data[i];
      if (c == '\n' || c == '\r') {
        if (!overflow_) emit(onLine);
        clear();
      } else if (len_ < N - 1) {
        buf_[len_++] = c;
      } else {
        overflow_ = true;
      }
    }
  }

  void clear() {
    len_ = 0;
    overflow_ = false;
  }

 private:
  static bool isBlank(char c) { return c == ' ' || c == '\t'; }

  template <typename F>
  void emit(F &onLine) {
    size_t start = 0, end = len_;
    while (end > start && isBlank(buf_[end - 1])) end--;
    while (start < end && isBlank(buf_[start])) start++;
    if (start == end) return;
    buf_[end] = '\0';
    onLine(buf_ + start);
  }

  char buf_[N];
  size_t len_ = 0;
  bool overflow_ = false;
};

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
