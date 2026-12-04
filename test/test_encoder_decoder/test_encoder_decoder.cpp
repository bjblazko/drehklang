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
  for (const Edge &e : edges) {
    const int step = decoder.edge(e.state, e.micros);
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
    total += decoder.edge(0b01, t);
    total += decoder.edge(0b11, t + 8000);
    total += decoder.edge(0b10, t + 8100);
    total += decoder.edge(0b11, t + 8200);
    t += 20000;
  }
  TEST_ASSERT_EQUAL(5, total);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_one_click_counts_once_in_both_modes);
  RUN_TEST(test_wobbling_on_a_detent_flickers_without_steadying);
  RUN_TEST(test_steady_ignores_the_wobble);
  RUN_TEST(test_steady_counts_a_fast_turn);
  return UNITY_END();
}
