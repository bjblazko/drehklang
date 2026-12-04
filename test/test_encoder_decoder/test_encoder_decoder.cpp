#include <unity.h>

#include <cstdlib>
#include <initializer_list>

#include "KnobDecoder.h"
#include "captured_edges.h"

using namespace drehklang::input;

void setUp() {}
void tearDown() {}

namespace {

struct Replay {
  int total = 0;
  int steps = 0;  // Every counted step, whichever way.
};

template <size_t N>
Replay replay(const Edge (&edges)[N], bool steady) {
  KnobDecoder decoder;
  decoder.setSteady(steady);
  Replay r;
  // The capture has no pin numbers: the pin is the bit that changed; a
  // repeated state is taken as the same pin again (never a trailing touch).
  uint8_t last = 0b11;
  KnobDecoder::Pin pin = KnobDecoder::Pin::A;
  for (const Edge &e : edges) {
    const uint8_t changed = e.state ^ last;
    if (changed & 0b10) pin = KnobDecoder::Pin::A;
    else if (changed & 0b01) pin = KnobDecoder::Pin::B;
    last = e.state;
    const int step = decoder.edge(pin, e.state, e.micros);
    r.total += step;
    r.steps += std::abs(step);
  }
  return r;
}

}  // namespace

void test_one_click_counts_once_in_both_modes() {
  for (bool steady : {false, true}) {
    TEST_ASSERT_EQUAL(1, replay(kOneClickCw, steady).total);
    TEST_ASSERT_EQUAL(1, replay(kOneClickCw, steady).steps);
    TEST_ASSERT_EQUAL(-1, replay(kOneClickCcw, steady).total);
    TEST_ASSERT_EQUAL(1, replay(kOneClickCcw, steady).steps);
  }
}

void test_wobbling_on_a_detent_flickers_without_steadying() {
  TEST_ASSERT_TRUE(replay(kWobble, false).steps > 10);
}

void test_steady_ignores_the_wobble() {
  // At most the one stray click the tester made while wobbling.
  TEST_ASSERT_TRUE(replay(kWobble, true).steps <= 1);
}

void test_steady_counts_a_fast_turn() {
  // Synthetic: five quick clicks clockwise, each the leading contact for
  // 8 ms, then the trailing touch 100 us after it opens.
  KnobDecoder decoder;
  decoder.setSteady(true);
  int total = 0;
  uint32_t t = 1000;
  for (int i = 0; i < 5; ++i) {
    total += decoder.edge(KnobDecoder::Pin::A, 0b01, t);
    total += decoder.edge(KnobDecoder::Pin::A, 0b11, t + 8000);
    total += decoder.edge(KnobDecoder::Pin::B, 0b10, t + 8100);
    total += decoder.edge(KnobDecoder::Pin::B, 0b11, t + 8200);
    t += 20000;
  }
  TEST_ASSERT_EQUAL(5, total);
}

void test_steady_counts_a_trailing_touch_read_too_late() {
  // B's touch was over before its interrupt read the pins: rest again.
  KnobDecoder decoder;
  decoder.setSteady(true);
  int total = decoder.edge(KnobDecoder::Pin::A, 0b01, 1000);
  total += decoder.edge(KnobDecoder::Pin::A, 0b11, 200000);
  total += decoder.edge(KnobDecoder::Pin::B, 0b11, 200050);
  TEST_ASSERT_EQUAL(1, total);
}

void test_steady_counts_a_handover_without_rest() {
  // B closed in the same instant A opened: 01 straight to 10.
  KnobDecoder decoder;
  decoder.setSteady(true);
  int total = decoder.edge(KnobDecoder::Pin::B, 0b01, 1000);
  total += decoder.edge(KnobDecoder::Pin::A, 0b10, 200000);
  total += decoder.edge(KnobDecoder::Pin::B, 0b11, 200100);
  TEST_ASSERT_EQUAL(1, total);
}

void test_steady_ignores_a_contact_bouncing_on_its_own() {
  KnobDecoder decoder;
  decoder.setSteady(true);
  int total = 0;
  uint32_t t = 1000;
  for (int i = 0; i < 10; ++i) {
    total += decoder.edge(KnobDecoder::Pin::B, 0b10, t);
    total += decoder.edge(KnobDecoder::Pin::B, 0b11, t + 150000);
    total += decoder.edge(KnobDecoder::Pin::B, 0b11, t + 150040);
    t += 400000;
  }
  TEST_ASSERT_EQUAL(0, total);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_one_click_counts_once_in_both_modes);
  RUN_TEST(test_wobbling_on_a_detent_flickers_without_steadying);
  RUN_TEST(test_steady_ignores_the_wobble);
  RUN_TEST(test_steady_counts_a_fast_turn);
  RUN_TEST(test_steady_counts_a_trailing_touch_read_too_late);
  RUN_TEST(test_steady_counts_a_handover_without_rest);
  RUN_TEST(test_steady_ignores_a_contact_bouncing_on_its_own);
  return UNITY_END();
}
