#include <unity.h>

#include "SelfCareChoices.h"

using namespace drehklang::selfcare;

void setUp() {}
void tearDown() {}

void test_level_steps_by_five_percent_and_clamps() {
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.65f, stepLevel(0.6f, 1));
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.5f, stepLevel(0.6f, -2));
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 1.0f, stepLevel(0.95f, 5));
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.0f, stepLevel(0.05f, -3));
  TEST_ASSERT_EQUAL_STRING("65 %", levelLabel(0.65f).c_str());
}

void test_timer_steps_are_kansos() {
  TEST_ASSERT_EQUAL(45, stepTimer(30, 1));
  TEST_ASSERT_EQUAL(90, stepTimer(60, 4));
  TEST_ASSERT_EQUAL(0, stepTimer(15, -3));
  TEST_ASSERT_EQUAL(15, stepTimer(0, 1));
  TEST_ASSERT_EQUAL(30, stepTimer(31, 0));  // an unknown stored value snaps to a step
  TEST_ASSERT_EQUAL_STRING("Endless", timerLabel(0).c_str());
  TEST_ASSERT_EQUAL_STRING("45 min", timerLabel(45).c_str());
}

void test_labels() {
  TEST_ASSERT_EQUAL_STRING("Pink", noiseLabel(NoiseKind::Pink));
  TEST_ASSERT_EQUAL_STRING("Music box", soundscapeLabel(SoundscapeKind::MusicBox));
  TEST_ASSERT_EQUAL_STRING("Falling asleep", groupLabel("sleep"));
  TEST_ASSERT_EQUAL_STRING("In between", groupLabel("day"));
  TEST_ASSERT_EQUAL_STRING("", groupLabel("unknown"));
}

void test_remaining_time_reads_as_minutes_and_seconds() {
  TEST_ASSERT_EQUAL_STRING("14:06", remainingLabel(845.2f).c_str());  // rounded up, as kanso's clock
  TEST_ASSERT_EQUAL_STRING("0:00", remainingLabel(0).c_str());
  TEST_ASSERT_EQUAL_STRING("Endless", remainingLabel(-1).c_str());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_level_steps_by_five_percent_and_clamps);
  RUN_TEST(test_timer_steps_are_kansos);
  RUN_TEST(test_labels);
  RUN_TEST(test_remaining_time_reads_as_minutes_and_seconds);
  return UNITY_END();
}
