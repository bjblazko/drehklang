#include <unity.h>

#include "ListPlaceMemory.h"

using namespace drehklang::navigation;

void setUp() {}
void tearDown() {}

namespace {
constexpr uintptr_t kTabA = 1, kTabB = 2;
}

void test_back_returns_to_the_row_left() {
  ListPlaceMemory memory;
  ListPlace place;
  memory.enter({kTabA, 0, ScreenKind::Artists}, place);
  memory.leave({kTabA, 0, ScreenKind::Artists}, {12, 480});
  TEST_ASSERT_FALSE(memory.enter({kTabA, 1, ScreenKind::Albums}, place));
  memory.leave({kTabA, 1, ScreenKind::Albums}, {3, 0});
  TEST_ASSERT_TRUE(memory.enter({kTabA, 0, ScreenKind::Artists}, place));
  TEST_ASSERT_EQUAL(12, place.row);
  TEST_ASSERT_EQUAL(480, place.scrollY);
}

void test_a_screen_opened_anew_starts_at_the_top() {
  ListPlaceMemory memory;
  ListPlace place;
  memory.enter({kTabA, 0, ScreenKind::Artists}, place);
  memory.leave({kTabA, 0, ScreenKind::Artists}, {12, 480});
  memory.enter({kTabA, 1, ScreenKind::Albums}, place);
  memory.leave({kTabA, 1, ScreenKind::Albums}, {5, 200});
  memory.enter({kTabA, 0, ScreenKind::Artists}, place);  // back
  memory.leave({kTabA, 0, ScreenKind::Artists}, {13, 520});
  // Another artist's albums: not the list left before.
  TEST_ASSERT_FALSE(memory.enter({kTabA, 1, ScreenKind::Albums}, place));
}

void test_redrawing_the_same_list_keeps_its_place() {
  ListPlaceMemory memory;
  ListPlace place;
  memory.enter({kTabA, 2, ScreenKind::PodcastShow}, place);
  memory.leave({kTabA, 2, ScreenKind::PodcastShow}, {40, 1900});
  TEST_ASSERT_TRUE(memory.enter({kTabA, 2, ScreenKind::PodcastShow}, place));
  TEST_ASSERT_EQUAL(40, place.row);
}

void test_a_non_list_screen_in_between_does_not_forget() {
  ListPlaceMemory memory;
  ListPlace place;
  memory.enter({kTabA, 1, ScreenKind::Tracks}, place);
  memory.leave({kTabA, 1, ScreenKind::Tracks}, {7, 300});
  memory.enter({kTabA, 2, ScreenKind::NowPlaying}, place);
  TEST_ASSERT_TRUE(memory.enter({kTabA, 1, ScreenKind::Tracks}, place));
  TEST_ASSERT_EQUAL(7, place.row);
}

void test_tabs_keep_their_own_places() {
  ListPlaceMemory memory;
  ListPlace place;
  memory.enter({kTabA, 1, ScreenKind::Albums}, place);
  memory.leave({kTabA, 1, ScreenKind::Albums}, {4, 100});
  memory.enter({kTabB, 1, ScreenKind::Albums}, place);
  memory.leave({kTabB, 1, ScreenKind::Albums}, {9, 400});
  TEST_ASSERT_TRUE(memory.enter({kTabA, 1, ScreenKind::Albums}, place));
  TEST_ASSERT_EQUAL(4, place.row);
}

void test_a_different_screen_at_the_same_depth_is_not_restored() {
  ListPlaceMemory memory;
  ListPlace place;
  memory.enter({kTabA, 0, ScreenKind::Artists}, place);
  memory.leave({kTabA, 0, ScreenKind::Artists}, {12, 480});
  TEST_ASSERT_FALSE(memory.enter({kTabA, 0, ScreenKind::AlbumsFlat}, place));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_back_returns_to_the_row_left);
  RUN_TEST(test_a_screen_opened_anew_starts_at_the_top);
  RUN_TEST(test_redrawing_the_same_list_keeps_its_place);
  RUN_TEST(test_a_non_list_screen_in_between_does_not_forget);
  RUN_TEST(test_tabs_keep_their_own_places);
  RUN_TEST(test_a_different_screen_at_the_same_depth_is_not_restored);
  return UNITY_END();
}
