#include <unity.h>

#include <string>
#include <vector>

#include "text_utils.h"

void setUp() {}
void tearDown() {}

static std::vector<std::string> feedAll(std::vector<const char *> writes) {
  LineBuffer<16> lines;
  std::vector<std::string> out;
  for (const char *w : writes) {
    lines.feed(w, strlen(w), [&](const char *line) { out.push_back(line); });
  }
  return out;
}

static void test_two_commands_in_one_write() {
  auto out = feedAll({"PING\nVOL 5\n"});
  TEST_ASSERT_EQUAL(2, out.size());
  TEST_ASSERT_EQUAL_STRING("PING", out[0].c_str());
  TEST_ASSERT_EQUAL_STRING("VOL 5", out[1].c_str());
}

static void test_command_split_across_writes() {
  auto out = feedAll({"RGB 1 ", "2 3", "\n"});
  TEST_ASSERT_EQUAL(1, out.size());
  TEST_ASSERT_EQUAL_STRING("RGB 1 2 3", out[0].c_str());
}

static void test_waits_for_newline() {
  TEST_ASSERT_EQUAL(0, feedAll({"PING"}).size());
}

static void test_blank_lines_and_crlf_are_skipped() {
  auto out = feedAll({"  \r\n\n\t PING \r\n"});
  TEST_ASSERT_EQUAL(1, out.size());
  TEST_ASSERT_EQUAL_STRING("PING", out[0].c_str());
}

static void test_too_long_line_is_dropped_whole() {
  auto out = feedAll({"0123456789ABCDEF\nOK\n"});  // 16 chars, buffer holds 15
  TEST_ASSERT_EQUAL(1, out.size());
  TEST_ASSERT_EQUAL_STRING("OK", out[0].c_str());
}

static void test_longest_line_that_fits() {
  auto out = feedAll({"0123456789ABCDE\n"});  // exactly 15 chars
  TEST_ASSERT_EQUAL(1, out.size());
  TEST_ASSERT_EQUAL_STRING("0123456789ABCDE", out[0].c_str());
}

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
  RUN_TEST(test_two_commands_in_one_write);
  RUN_TEST(test_command_split_across_writes);
  RUN_TEST(test_waits_for_newline);
  RUN_TEST(test_blank_lines_and_crlf_are_skipped);
  RUN_TEST(test_too_long_line_is_dropped_whole);
  RUN_TEST(test_longest_line_that_fits);
  RUN_TEST(test_tag_line_breaks_become_spaces);
  RUN_TEST(test_tag_cut_keeps_whole_greek_letters);
  RUN_TEST(test_tag_cut_drops_3_byte_letter);
  RUN_TEST(test_tag_ascii_cut);
  return UNITY_END();
}
