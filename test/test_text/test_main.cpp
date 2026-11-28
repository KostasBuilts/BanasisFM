#include <unity.h>

#include "text_utils.h"

void setUp() {}
void tearDown() {}

static void test_tag_line_breaks_become_spaces() {
  char dst[16];
  copyTag(dst, sizeof(dst), "a\nb\rc");
  TEST_ASSERT_EQUAL_STRING("a b c", dst);
}

static void test_tag_cut_keeps_whole_greek_letters() {
  char dst[4];
  copyTag(dst, sizeof(dst), "αβγ");  // 2 bytes per letter, room for 3 bytes
  TEST_ASSERT_EQUAL_STRING("α", dst);

  char dst5[5];
  copyTag(dst5, sizeof(dst5), "αβγ");  // room for 4 bytes: 2 letters exactly
  TEST_ASSERT_EQUAL_STRING("αβ", dst5);
}

static void test_tag_cut_drops_3_byte_letter() {
  char dst[3];
  copyTag(dst, sizeof(dst), "€x");  // € is 3 bytes, room for 2
  TEST_ASSERT_EQUAL_STRING("", dst);
}

static void test_tag_ascii_cut() {
  char dst[4];
  copyTag(dst, sizeof(dst), "hello");
  TEST_ASSERT_EQUAL_STRING("hel", dst);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_tag_line_breaks_become_spaces);
  RUN_TEST(test_tag_cut_keeps_whole_greek_letters);
  RUN_TEST(test_tag_cut_drops_3_byte_letter);
  RUN_TEST(test_tag_ascii_cut);
  return UNITY_END();
}
