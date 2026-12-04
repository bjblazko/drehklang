#include <unity.h>

#include <map>
#include <string>
#include <vector>

#include "PodcastContinue.h"

using namespace drehklang::podcast;

void setUp() {}
void tearDown() {}

namespace {

Episode ep(const char *name, int64_t published, EpisodeState state) {
  Episode e;
  e.guid = name;
  e.title = name;
  e.publishedUnix = published;
  e.state = state;
  if (state == EpisodeState::Downloaded || state == EpisodeState::Played) {
    e.filePath = std::string("/Podcasts/") + name + ".mp3";
  }
  return e;
}

// Two invented podcasts, each newest first (as mergeFeed leaves them).
std::vector<PodcastState> library() {
  PodcastState a;
  a.title = "A";
  a.episodes = {ep("a5", 500, EpisodeState::Downloaded), ep("a4", 400, EpisodeState::Listed),
                ep("a3", 300, EpisodeState::Played), ep("a2", 200, EpisodeState::Downloaded),
                ep("a1", 100, EpisodeState::Downloaded)};
  PodcastState b;
  b.title = "B";
  b.episodes = {ep("b6", 600, EpisodeState::Downloaded), ep("b4", 350, EpisodeState::Downloaded),
                ep("b1", 150, EpisodeState::Played)};
  return {a, b};
}

std::string title(const std::vector<PodcastState> &states, const EpisodeLocation &at) {
  return states[at.podcast].episodes[at.episode].title;
}

class MemoryStore : public drehklang::playback::KeyValueStore {
 public:
  bool getU8(const std::string &key, uint8_t &out) override {
    auto it = values.find(key);
    if (it == values.end()) return false;
    out = it->second;
    return true;
  }
  void setU8(const std::string &key, uint8_t value) override { values[key] = value; }
  std::map<std::string, uint8_t> values;
};

}  // namespace

void test_feed_older_skips_played_and_unloaded() {
  auto states = library();
  EpisodeLocation next;
  // a5 just ended (the keeper marked it played already).
  states[0].episodes[0].state = EpisodeState::Played;
  TEST_ASSERT_TRUE(nextEpisode(states, {0, 0}, ContinueScope::Feed, ContinueOrder::Older, next));
  TEST_ASSERT_EQUAL_STRING("a2", title(states, next).c_str());
}

void test_feed_newer_walks_towards_the_top() {
  auto states = library();
  EpisodeLocation next;
  states[0].episodes[4].state = EpisodeState::Played;  // a1 ended
  TEST_ASSERT_TRUE(nextEpisode(states, {0, 4}, ContinueScope::Feed, ContinueOrder::Newer, next));
  TEST_ASSERT_EQUAL_STRING("a2", title(states, next).c_str());
  states[0].episodes[3].state = EpisodeState::Played;  // a2 ended
  TEST_ASSERT_TRUE(nextEpisode(states, {0, 3}, ContinueScope::Feed, ContinueOrder::Newer, next));
  TEST_ASSERT_EQUAL_STRING("a5", title(states, next).c_str());
}

void test_feed_never_leaves_its_podcast() {
  auto states = library();
  EpisodeLocation next;
  states[0].episodes[0].state = EpisodeState::Played;  // a5, the newest of A
  TEST_ASSERT_FALSE(nextEpisode(states, {0, 0}, ContinueScope::Feed, ContinueOrder::Newer, next));
  states[0].episodes[4].state = EpisodeState::Played;  // a1, the oldest of A
  TEST_ASSERT_FALSE(nextEpisode(states, {0, 4}, ContinueScope::Feed, ContinueOrder::Older, next));
}

void test_new_crosses_podcasts_by_date() {
  auto states = library();
  EpisodeLocation next;
  states[0].episodes[0].state = EpisodeState::Played;  // a5 (500) ended
  TEST_ASSERT_TRUE(nextEpisode(states, {0, 0}, ContinueScope::New, ContinueOrder::Older, next));
  TEST_ASSERT_EQUAL_STRING("b4", title(states, next).c_str());
  TEST_ASSERT_TRUE(nextEpisode(states, {0, 0}, ContinueScope::New, ContinueOrder::Newer, next));
  TEST_ASSERT_EQUAL_STRING("b6", title(states, next).c_str());
}

void test_nothing_left_means_no_next() {
  auto states = library();
  for (auto &state : states) {
    for (auto &e : state.episodes) {
      if (e.state == EpisodeState::Downloaded) e.state = EpisodeState::Played;
    }
  }
  EpisodeLocation next;
  TEST_ASSERT_FALSE(nextEpisode(states, {1, 0}, ContinueScope::New, ContinueOrder::Older, next));
  TEST_ASSERT_FALSE(nextEpisode(states, {7, 0}, ContinueScope::Feed, ContinueOrder::Older, next));
}

void test_setting_defaults_and_persists() {
  MemoryStore store;
  ContinueSetting setting(store);
  setting.begin();
  TEST_ASSERT_TRUE(setting.enabled());
  TEST_ASSERT_TRUE(setting.order() == ContinueOrder::Newer);
  setting.setEnabled(false);
  setting.setOrder(ContinueOrder::Older);
  ContinueSetting again(store);
  again.begin();
  TEST_ASSERT_FALSE(again.enabled());
  TEST_ASSERT_TRUE(again.order() == ContinueOrder::Older);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_feed_older_skips_played_and_unloaded);
  RUN_TEST(test_feed_newer_walks_towards_the_top);
  RUN_TEST(test_feed_never_leaves_its_podcast);
  RUN_TEST(test_new_crosses_podcasts_by_date);
  RUN_TEST(test_nothing_left_means_no_next);
  RUN_TEST(test_setting_defaults_and_persists);
  return UNITY_END();
}
