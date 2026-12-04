#include <unity.h>

#include <string>

#include "Catalogue.h"

using namespace drehklang::selfcare;

void setUp() {}
void tearDown() {}

namespace {
// Invented: not kanso's text.
const char *kText =
    "voice\tnova\tNova (Testsprecherin)\tNova (test speaker)\n"
    "med\tteich\tday\t5\t0\tAm Teich\tBy the pond\n"
    "line\t4\n"
    "line\t12.5\n"
    "med\tnacht\tsleep\t15\t1\tGute Nacht\tGood night\n"
    "line\t6\n"
    "future\twhatever\n";
}  // namespace

void test_parses_voices_meditations_and_lines() {
  Catalogue c;
  TEST_ASSERT_TRUE(parseCatalogue(kText, c));
  TEST_ASSERT_EQUAL(1, c.voices.size());
  TEST_ASSERT_EQUAL_STRING("nova", c.voices[0].id.c_str());
  TEST_ASSERT_EQUAL_STRING("Nova (test speaker)", c.voices[0].name[1].c_str());
  TEST_ASSERT_EQUAL(2, c.meditations.size());
  const auto &m = c.meditations[0];
  TEST_ASSERT_EQUAL_STRING("teich", m.id.c_str());
  TEST_ASSERT_EQUAL(5, m.minutes);
  TEST_ASSERT_EQUAL_STRING("Am Teich", m.title[0].c_str());
  TEST_ASSERT_EQUAL_STRING("By the pond", m.title[1].c_str());
  TEST_ASSERT_EQUAL(2, m.pauses.size());
  TEST_ASSERT_EQUAL_FLOAT(12.5f, m.pauses[1]);
}

void test_quiet_end_and_groups_survive() {
  Catalogue c;
  TEST_ASSERT_TRUE(parseCatalogue(kText, c));
  TEST_ASSERT_FALSE(c.meditations[0].quietEnd);
  TEST_ASSERT_TRUE(c.meditations[1].quietEnd);
  TEST_ASSERT_EQUAL_STRING("day", c.meditations[0].group.c_str());
  TEST_ASSERT_EQUAL_STRING("sleep", c.meditations[1].group.c_str());
}

void test_line_before_med_fails() {
  Catalogue c;
  TEST_ASSERT_FALSE(parseCatalogue("line\t4\n", c));
  TEST_ASSERT_FALSE(parseCatalogue("med\tx\tday\tfive\t0\tA\tB\n", c));
}

void test_clip_path() {
  TEST_ASSERT_EQUAL_STRING("/SelfCare/orion/en/sleep-12.wav", clipPath("orion", 1, "sleep", 11).c_str());
  TEST_ASSERT_EQUAL_STRING("/SelfCare/lyra/de/pause-01.wav", clipPath("lyra", 0, "pause", 0).c_str());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_parses_voices_meditations_and_lines);
  RUN_TEST(test_quiet_end_and_groups_survive);
  RUN_TEST(test_line_before_med_fails);
  RUN_TEST(test_clip_path);
  return UNITY_END();
}
