#include <unity.h>

#include <string>
#include <vector>

#include "EpisodeFileName.h"
#include "PodcastRules.h"

using namespace drehklang::podcast;

void setUp() {}
void tearDown() {}

namespace {

constexpr int64_t kDay = 86400;
constexpr int64_t kBase = 1793613600;  // 2026-11-02 10:00 UTC

std::vector<FeedItem> items(int count, int64_t newest = kBase) {
  std::vector<FeedItem> out;
  for (int i = 0; i < count; ++i) {
    FeedItem item;
    // An episode is its date here, as it would be in a real feed.
    item.publishedUnix = newest - i * kDay;
    item.guid = "g" + std::to_string(item.publishedUnix);
    item.title = "Folge " + std::to_string(item.publishedUnix / kDay);
    item.enclosureUrl = "https://example.org/" + std::to_string(item.publishedUnix) + ".mp3";
    item.mimeType = "audio/mpeg";
    item.lengthBytes = 1000;
    out.push_back(item);
  }
  return out;
}

PodcastState feed(const std::string &title, int count, int64_t newest = kBase) {
  PodcastState state;
  state.feedUrl = "https://example.org/" + title;
  mergeFeed(state, FeedChannel{title, ""}, items(count, newest));
  return state;
}

}  // namespace

void test_first_seen_feed_brings_only_its_newest() {
  std::vector<PodcastState> states{feed("Erstkontakt", 50)};
  auto jobs = chooseDownloads(states);
  TEST_ASSERT_EQUAL(1, jobs.size());
  TEST_ASSERT_EQUAL_STRING(("g" + std::to_string(kBase)).c_str(), jobs[0].guid.c_str());
  TEST_ASSERT_TRUE(states[0].seenBefore);
  TEST_ASSERT_EQUAL_INT64(kBase, states[0].newestSeenUnix);
  // Chosen means requested: a download cut short is chosen again next time.
  TEST_ASSERT_EQUAL(static_cast<int>(EpisodeState::Requested), static_cast<int>(states[0].episodes[0].state));
  TEST_ASSERT_EQUAL(1, chooseDownloads(states).size());
}

void test_known_feed_brings_at_most_three_new() {
  std::vector<PodcastState> states{feed("Bekannt", 10)};
  chooseDownloads(states);
  states[0].episodes[0].state = EpisodeState::Downloaded;
  mergeFeed(states[0], FeedChannel{"Bekannt", ""}, items(15, kBase + 5 * kDay));
  auto jobs = chooseDownloads(states);
  TEST_ASSERT_EQUAL(3, jobs.size());
  TEST_ASSERT_EQUAL_INT64(kBase + 5 * kDay, jobs[0].publishedUnix);
  TEST_ASSERT_EQUAL_INT64(kBase + 3 * kDay, jobs[2].publishedUnix);
}

void test_requested_old_episode_is_included() {
  std::vector<PodcastState> states{feed("Archiv", 20)};
  chooseDownloads(states);
  states[0].episodes[0].state = EpisodeState::Downloaded;
  toggleRequested(states[0].episodes[12]);
  auto jobs = chooseDownloads(states);
  TEST_ASSERT_EQUAL(1, jobs.size());
  TEST_ASSERT_EQUAL_STRING(states[0].episodes[12].guid.c_str(), jobs[0].guid.c_str());
}

void test_jobs_are_newest_first_across_feeds() {
  std::vector<PodcastState> states{feed("A", 3, kBase), feed("B", 3, kBase + kDay)};
  auto jobs = chooseDownloads(states);
  TEST_ASSERT_EQUAL(2, jobs.size());
  TEST_ASSERT_EQUAL_INT64(kBase + kDay, jobs[0].publishedUnix);
}

void test_rename_keeps_file_path() {
  PodcastState state = feed("Alter Name", 2);
  state.episodes[0].state = EpisodeState::Downloaded;
  state.episodes[0].filePath = "/Podcasts/Alter Name/x.mp3";
  state.episodes[0].filePosition = 777;
  mergeFeed(state, FeedChannel{"Neuer Name", ""}, items(2));
  TEST_ASSERT_EQUAL_STRING("Neuer Name", state.title.c_str());
  TEST_ASSERT_EQUAL_STRING("/Podcasts/Alter Name/x.mp3", state.episodes[0].filePath.c_str());
  TEST_ASSERT_EQUAL(777, state.episodes[0].filePosition);
  TEST_ASSERT_EQUAL(static_cast<int>(EpisodeState::Downloaded), static_cast<int>(state.episodes[0].state));
}

void test_vanished_item_with_a_file_is_kept() {
  PodcastState state = feed("Kurz", 3);
  state.episodes[2].state = EpisodeState::Downloaded;
  state.episodes[2].filePath = "/Podcasts/Kurz/old.mp3";
  mergeFeed(state, FeedChannel{"Kurz", ""}, items(1));
  TEST_ASSERT_EQUAL(2, state.episodes.size());
}

void test_expire_after_five_days() {
  PodcastState state = feed("Alt", 2);
  markPlayed(state.episodes[0], kBase);
  state.episodes[0].filePath = "/Podcasts/Alt/a.mp3";
  TEST_ASSERT_EQUAL(0, expire(state, kBase + 432000).size());
  auto gone = expire(state, kBase + 432001);
  TEST_ASSERT_EQUAL(1, gone.size());
  TEST_ASSERT_EQUAL_STRING("/Podcasts/Alt/a.mp3", gone[0].c_str());
  TEST_ASSERT_EQUAL(static_cast<int>(EpisodeState::Listed), static_cast<int>(state.episodes[0].state));
  TEST_ASSERT_TRUE(state.episodes[0].filePath.empty());
}

void test_unknown_time_deletes_nothing() {
  PodcastState state = feed("Uhrlos", 1);
  markPlayed(state.episodes[0], kBase);
  state.episodes[0].filePath = "/x.mp3";
  TEST_ASSERT_EQUAL(0, expire(state, 0).size());
  TEST_ASSERT_EQUAL(static_cast<int>(EpisodeState::Played), static_cast<int>(state.episodes[0].state));
}

void test_played_without_time_gets_stamped() {
  PodcastState state = feed("Später", 1);
  markPlayed(state.episodes[0], 0);
  TEST_ASSERT_EQUAL(0, expire(state, kBase).size());
  TEST_ASSERT_EQUAL_INT64(kBase, state.episodes[0].playedAtUnix);
}

void test_unplayed_and_requested_toggles() {
  Episode e;
  e.state = EpisodeState::Listed;
  toggleRequested(e);
  TEST_ASSERT_EQUAL(static_cast<int>(EpisodeState::Requested), static_cast<int>(e.state));
  toggleRequested(e);
  TEST_ASSERT_EQUAL(static_cast<int>(EpisodeState::Listed), static_cast<int>(e.state));
  e.state = EpisodeState::Downloaded;
  e.filePosition = 50;
  markPlayed(e, kBase);
  markUnplayed(e);
  TEST_ASSERT_EQUAL(static_cast<int>(EpisodeState::Downloaded), static_cast<int>(e.state));
  TEST_ASSERT_EQUAL(0, e.filePosition);
  TEST_ASSERT_EQUAL_INT64(0, e.playedAtUnix);
  toggleRequested(e);  // no effect on a downloaded episode
  TEST_ASSERT_EQUAL(static_cast<int>(EpisodeState::Downloaded), static_cast<int>(e.state));
}

void test_new_episodes_across_feeds_newest_first() {
  std::vector<PodcastState> states{feed("A", 3, kBase), feed("B", 3, kBase + kDay / 2)};
  states[0].episodes[0].state = EpisodeState::Downloaded;
  states[0].episodes[1].state = EpisodeState::Played;
  states[1].episodes[0].state = EpisodeState::Downloaded;
  states[1].episodes[2].state = EpisodeState::Downloaded;
  auto list = newEpisodes(states);
  TEST_ASSERT_EQUAL(3, list.size());
  TEST_ASSERT_EQUAL_STRING("B", list[0].podcast->title.c_str());
  TEST_ASSERT_EQUAL_STRING("A", list[1].podcast->title.c_str());
  TEST_ASSERT_EQUAL_INT64(kBase + kDay / 2 - 2 * kDay, list[2].episode->publishedUnix);
}

void test_episode_path_is_fat_safe() {
  std::string path = episodePath("Wissen: Heute?", kBase, "Folge 7: A/B?", "https://x.org/a/f.m4a?x=1", "audio/mpeg");
  TEST_ASSERT_EQUAL_STRING("/Podcasts/Wissen_ Heute_/2026-11-02 Folge 7_ A_B_.m4a", path.c_str());
  TEST_ASSERT_EQUAL_STRING("/Podcasts/P/2026-11-02 t.mp3",
                           episodePath("P", kBase, "t", "https://x.org/stream", "audio/mpeg").c_str());
  TEST_ASSERT_EQUAL_STRING("/Podcasts/P/2026-11-02 t.ogg",
                           episodePath("P", kBase, "t.", "https://x.org/stream", "audio/ogg").c_str());
  std::string longTitle;
  for (int i = 0; i < 150; ++i) longTitle += "\xC3\xA4";  // 300 bytes of ä
  std::string p = episodePath("P", kBase, longTitle, "https://x.org/a.mp3", "");
  std::string name = p.substr(p.rfind('/') + 1);
  TEST_ASSERT_TRUE(name.size() <= 100 + 4);
  TEST_ASSERT_TRUE((static_cast<unsigned char>(name[name.size() - 5]) & 0xC0) != 0xC0);
}

void test_list_date_and_state_line() {
  TEST_ASSERT_EQUAL_STRING("2 Nov 2026", listDate(kBase).c_str());
  TEST_ASSERT_EQUAL_STRING("", listDate(0).c_str());
  Episode e;
  e.publishedUnix = kBase;
  e.durationSeconds = 1243;
  e.state = EpisodeState::Listed;
  TEST_ASSERT_EQUAL_STRING("2 Nov 2026 \xC2\xB7 not loaded", episodeLine(e).c_str());
  e.state = EpisodeState::Requested;
  TEST_ASSERT_EQUAL_STRING("2 Nov 2026 \xC2\xB7 queued", episodeLine(e).c_str());
  e.state = EpisodeState::Downloaded;
  TEST_ASSERT_EQUAL_STRING("2 Nov 2026 \xC2\xB7 21 min", episodeLine(e).c_str());
  e.elapsedSeconds = 600;
  TEST_ASSERT_EQUAL_STRING("2 Nov 2026 \xC2\xB7 11 min left", episodeLine(e).c_str());
  e.state = EpisodeState::Played;
  TEST_ASSERT_EQUAL_STRING("2 Nov 2026 \xC2\xB7 played", episodeLine(e).c_str());
  e.publishedUnix = 0;
  TEST_ASSERT_EQUAL_STRING("played", episodeLine(e).c_str());
}

void test_expire_says_whether_it_changed_anything() {
  PodcastState state = feed("Ruhig", 2);
  bool changed = true;
  expire(state, kBase, &changed);
  TEST_ASSERT_FALSE(changed);  // nothing played: nothing to save
  markPlayed(state.episodes[0], 0);
  expire(state, kBase, &changed);
  TEST_ASSERT_TRUE(changed);  // stamped
  expire(state, kBase + 1, &changed);
  TEST_ASSERT_FALSE(changed);
  expire(state, kBase + 432001, &changed);
  TEST_ASSERT_TRUE(changed);  // gone after five days
}

void test_new_lists_queued_episodes_too() {
  std::vector<PodcastState> states{feed("A", 3, kBase)};
  states[0].episodes[0].state = EpisodeState::Requested;
  states[0].episodes[1].state = EpisodeState::Downloaded;
  states[0].episodes[2].state = EpisodeState::Listed;
  auto list = newEpisodes(states);
  TEST_ASSERT_EQUAL(2, list.size());
  TEST_ASSERT_TRUE(list[0].episode->state == EpisodeState::Requested);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_first_seen_feed_brings_only_its_newest);
  RUN_TEST(test_known_feed_brings_at_most_three_new);
  RUN_TEST(test_requested_old_episode_is_included);
  RUN_TEST(test_jobs_are_newest_first_across_feeds);
  RUN_TEST(test_rename_keeps_file_path);
  RUN_TEST(test_vanished_item_with_a_file_is_kept);
  RUN_TEST(test_expire_after_five_days);
  RUN_TEST(test_unknown_time_deletes_nothing);
  RUN_TEST(test_played_without_time_gets_stamped);
  RUN_TEST(test_expire_says_whether_it_changed_anything);
  RUN_TEST(test_new_lists_queued_episodes_too);
  RUN_TEST(test_unplayed_and_requested_toggles);
  RUN_TEST(test_new_episodes_across_feeds_newest_first);
  RUN_TEST(test_episode_path_is_fat_safe);
  RUN_TEST(test_list_date_and_state_line);
  return UNITY_END();
}
