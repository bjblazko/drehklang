#include <unity.h>

#include "EpisodePositionKeeper.h"
#include "FakeFiles.h"
#include "FeedList.h"
#include "PodcastLibrary.h"

using namespace drehklang::podcast;

void setUp() {}
void tearDown() {}

namespace {

constexpr int64_t kNow = 1793613600;

PodcastState show(const std::string &title, int episodes) {
  PodcastState s;
  s.feedUrl = "https://example.org/" + title;
  s.title = title;
  for (int i = 0; i < episodes; ++i) {
    Episode e;
    e.guid = title + std::to_string(i);
    e.title = "Folge " + std::to_string(i);
    e.publishedUnix = kNow - i * 86400;
    e.state = EpisodeState::Downloaded;
    e.filePath = "/Podcasts/" + title + "/" + std::to_string(i) + ".mp3";
    s.episodes.push_back(e);
  }
  return s;
}

struct World {
  FakeFiles files;
  PodcastLibrary library{files};
  World() {
    AtomicStateStore store(files);
    store.save(stateFileName("https://example.org/Zebra"), show("Zebra", 2));
    store.save(stateFileName("https://example.org/Ameise"), show("Ameise", 3));
  }
  Episode onCard(const std::string &title, int index) {
    PodcastState s;
    AtomicStateStore(files).load(stateFileName("https://example.org/" + title), s);
    return s.episodes[index];
  }
};

PlaybackView playing(const std::string &path, uint32_t position, uint32_t elapsed) {
  return PlaybackView{path, position, elapsed, true};
}

}  // namespace

void test_podcasts_are_sorted_by_title() {
  World w;
  TEST_ASSERT_EQUAL(2, w.library.states().size());
  TEST_ASSERT_EQUAL_STRING("Ameise", w.library.states()[0].title.c_str());
}

void test_an_episode_is_found_by_its_file() {
  World w;
  EpisodeLocation at;
  TEST_ASSERT_TRUE(w.library.find("/Podcasts/Zebra/1.mp3", at));
  TEST_ASSERT_EQUAL(1, at.podcast);
  TEST_ASSERT_EQUAL(1, at.episode);
  TEST_ASSERT_FALSE(w.library.find("/Music/a.mp3", at));
}

void test_a_change_is_saved_to_the_card() {
  World w;
  EpisodeLocation at{0, 2};
  markPlayed(w.library.episode(at), kNow);
  w.library.save(at.podcast);
  TEST_ASSERT_EQUAL(static_cast<int>(EpisodeState::Played), static_cast<int>(w.onCard("Ameise", 2).state));
}

void test_position_is_saved_after_thirty_seconds_not_before() {
  World w;
  EpisodePositionKeeper keeper(w.library);
  keeper.tick(0, playing("/Podcasts/Ameise/0.mp3", 1000, 10));
  keeper.tick(2000, playing("/Podcasts/Ameise/0.mp3", 5000, 12));
  TEST_ASSERT_EQUAL(0, w.onCard("Ameise", 0).filePosition);
  keeper.tick(30000, playing("/Podcasts/Ameise/0.mp3", 90000, 40));
  TEST_ASSERT_EQUAL(90000, w.onCard("Ameise", 0).filePosition);
  TEST_ASSERT_EQUAL(40, w.onCard("Ameise", 0).elapsedSeconds);
}

void test_pausing_saves_at_once() {
  World w;
  EpisodePositionKeeper keeper(w.library);
  keeper.tick(0, playing("/Podcasts/Ameise/0.mp3", 1000, 10));
  keeper.tick(2000, PlaybackView{"/Podcasts/Ameise/0.mp3", 7000, 14, false});
  TEST_ASSERT_EQUAL(7000, w.onCard("Ameise", 0).filePosition);
}

void test_the_end_marks_played_with_the_time() {
  World w;
  EpisodePositionKeeper keeper(w.library);
  keeper.tick(0, playing("/Podcasts/Zebra/0.mp3", 1000, 10));
  keeper.trackFinished("/Podcasts/Zebra/0.mp3", kNow);
  keeper.tick(2000, PlaybackView{"/Podcasts/Zebra/0.mp3", 99999, 3000, false});
  Episode e = w.onCard("Zebra", 0);
  TEST_ASSERT_EQUAL(static_cast<int>(EpisodeState::Played), static_cast<int>(e.state));
  TEST_ASSERT_EQUAL_INT64(kNow, e.playedAtUnix);
  TEST_ASSERT_EQUAL(0, e.filePosition);
}

void test_other_files_are_ignored() {
  World w;
  EpisodePositionKeeper keeper(w.library);
  keeper.tick(0, playing("/Music/x.mp3", 1000, 10));
  keeper.trackFinished("/Music/x.mp3", kNow);
  keeper.tick(40000, PlaybackView{"/Music/x.mp3", 2000, 20, false});
  TEST_ASSERT_EQUAL(static_cast<int>(EpisodeState::Downloaded), static_cast<int>(w.onCard("Ameise", 0).state));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_podcasts_are_sorted_by_title);
  RUN_TEST(test_an_episode_is_found_by_its_file);
  RUN_TEST(test_a_change_is_saved_to_the_card);
  RUN_TEST(test_position_is_saved_after_thirty_seconds_not_before);
  RUN_TEST(test_pausing_saves_at_once);
  RUN_TEST(test_the_end_marks_played_with_the_time);
  RUN_TEST(test_other_files_are_ignored);
  return UNITY_END();
}
