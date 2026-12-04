#include <unity.h>

#include <map>
#include <string>

#include "FeedList.h"
#include "PodcastSync.h"

using namespace drehklang::podcast;

void setUp() {}
void tearDown() {}

namespace {

class FakeFiles : public Files {
 public:
  std::map<std::string, std::vector<uint8_t>> files;
  uint64_t free = 1ull << 40;

  bool read(const std::string &path, std::vector<uint8_t> &out) override {
    auto it = files.find(path);
    if (it == files.end()) return false;
    out = it->second;
    return true;
  }
  bool write(const std::string &path, const std::vector<uint8_t> &data) override {
    files[path] = data;
    return true;
  }
  bool remove(const std::string &path) override { return files.erase(path) > 0; }
  bool rename(const std::string &from, const std::string &to) override {
    if (!files.count(from) || files.count(to)) return false;
    files[to] = files[from];
    files.erase(from);
    return true;
  }
  bool exists(const std::string &path) override { return files.count(path) > 0; }
  std::vector<std::string> list(const std::string &dir) override {
    std::vector<std::string> names;
    for (const auto &entry : files) {
      const std::string prefix = dir + "/";
      if (entry.first.rfind(prefix, 0) == 0 && entry.first.find('/', prefix.size()) == std::string::npos) {
        names.push_back(entry.first.substr(prefix.size()));
      }
    }
    return names;
  }
  uint64_t freeBytes() override { return free; }
  uint64_t size(const std::string &path) override {
    auto it = files.find(path);
    return it == files.end() ? 0 : it->second.size();
  }
};

struct Resource {
  std::string body;
  std::string etag;
  bool supportsRange = true;
  int64_t dateUnix = 0;  // The server's Date header; 0: none sent.
};

class FakeFetcher : public Fetcher {
 public:
  std::map<std::string, Resource> resources;
  std::vector<std::map<std::string, std::string>> requests;
  std::vector<std::string> urls;
  // Stops the next body of `cutUrl` after this many bytes, like a power
  // cut would.
  std::string cutUrl;
  size_t cutAfter = SIZE_MAX;
  std::atomic<bool> *cancelAfterFirstChunk = nullptr;

  FetchResult get(const std::string &url, const std::map<std::string, std::string> &headers,
                  const std::function<bool(const FetchResult &)> &onHeaders,
                  const std::function<bool(const uint8_t *, size_t)> &sink,
                  const std::atomic<bool> &cancel) override {
    requests.push_back(headers);
    urls.push_back(url);
    FetchResult result;
    auto it = resources.find(url);
    if (it == resources.end()) {
      result.status = 404;
      onHeaders(result);
      return result;
    }
    const Resource &res = it->second;
    result.etag = res.etag;
    result.dateUnix = res.dateUnix;
    auto inm = headers.find("If-None-Match");
    if (inm != headers.end() && inm->second == res.etag) {
      result.status = 304;
      onHeaders(result);
      return result;
    }
    size_t from = 0;
    auto range = headers.find("Range");
    if (range != headers.end() && res.supportsRange) {
      from = std::stoul(range->second.substr(6));
      if (from >= res.body.size()) {
        result.status = 416;
        onHeaders(result);
        return result;
      }
      result.status = 206;
    } else {
      result.status = 200;
    }
    result.contentLength = static_cast<int64_t>(res.body.size() - from);
    if (!onHeaders(result)) return result;
    size_t sent = 0;
    const size_t chunk = 7;
    for (size_t i = from; i < res.body.size(); i += chunk) {
      if (cancel.load()) return result;
      size_t n = std::min(chunk, res.body.size() - i);
      if (url == cutUrl && sent + n > cutAfter) {
        cutAfter = SIZE_MAX;
        return result;  // Connection lost.
      }
      if (!sink(reinterpret_cast<const uint8_t *>(res.body.data() + i), n)) return result;
      sent += n;
      if (cancelAfterFirstChunk) cancelAfterFirstChunk->store(true);
    }
    result.closedCleanly = true;
    return result;
  }
};

const char *kFeedUrl = "https://example.org/feed";

std::string feedXml(int episodes) {
  std::string xml = "<rss><channel><title>Testfunk</title>";
  for (int i = 0; i < episodes; ++i) {
    const int day = 10 - i;
    xml += "<item><title>Folge " + std::to_string(day) + "</title><guid>g" + std::to_string(day) +
           "</guid><pubDate>" + std::to_string(day) +
           " Nov 2026 10:00:00 GMT</pubDate><enclosure url=\"https://example.org/e" + std::to_string(day) +
           ".mp3\" length=\"40\" type=\"audio/mpeg\"/></item>";
  }
  return xml + "</channel></rss>";
}

std::string episodeBody(int day) {
  std::string body;
  for (int i = 0; i < 40; ++i) body += static_cast<char>('a' + (day + i) % 26);
  return body;
}

struct World {
  FakeFiles files;
  FakeFetcher fetcher;
  std::atomic<bool> cancel{false};

  World() {
    fetcher.resources[kFeedUrl] = Resource{feedXml(5), "\"v1\""};
    for (int day = 6; day <= 10; ++day) {
      fetcher.resources["https://example.org/e" + std::to_string(day) + ".mp3"] = Resource{episodeBody(day)};
    }
  }
  SyncProgress run() {
    PodcastSync sync(files, fetcher);
    return sync.run({kFeedUrl}, 1793613600, cancel, [](const SyncProgress &) {});
  }
  PodcastState state() {
    PodcastState s;
    AtomicStateStore(files).load(stateFileName(kFeedUrl), s);
    return s;
  }
  std::string file(const std::string &path) {
    auto &bytes = files.files[path];
    return std::string(bytes.begin(), bytes.end());
  }
};

const char *kNewestPath = "/Podcasts/Testfunk/2026-11-10 Folge 10.mp3";

}  // namespace

void test_new_feed_loads_its_newest_episode() {
  World w;
  SyncProgress done = w.run();
  TEST_ASSERT_EQUAL(static_cast<int>(SyncProgress::Phase::Done), static_cast<int>(done.phase));
  TEST_ASSERT_EQUAL(1, done.newEpisodes);
  TEST_ASSERT_EQUAL_STRING(episodeBody(10).c_str(), w.file(kNewestPath).c_str());
  TEST_ASSERT_FALSE(w.files.exists(std::string(kNewestPath) + ".part"));
  PodcastState s = w.state();
  TEST_ASSERT_EQUAL(5, s.episodes.size());
  TEST_ASSERT_EQUAL(static_cast<int>(EpisodeState::Downloaded), static_cast<int>(s.episodes[0].state));
  TEST_ASSERT_EQUAL_STRING(kNewestPath, s.episodes[0].filePath.c_str());
  TEST_ASSERT_EQUAL_STRING("\"v1\"", s.etag.c_str());
}

void test_interrupted_download_resumes() {
  World w;
  w.fetcher.cutUrl = "https://example.org/e10.mp3";
  w.fetcher.cutAfter = 14;
  w.run();
  TEST_ASSERT_EQUAL(14, w.files.size(std::string(kNewestPath) + ".part"));
  TEST_ASSERT_FALSE(w.files.exists(kNewestPath));
  w.fetcher.requests.clear();
  w.fetcher.urls.clear();
  w.run();
  bool ranged = false;
  for (size_t i = 0; i < w.fetcher.urls.size(); ++i) {
    if (w.fetcher.urls[i] == "https://example.org/e10.mp3") {
      ranged = w.fetcher.requests[i].count("Range") && w.fetcher.requests[i].at("Range") == "bytes=14-";
    }
  }
  TEST_ASSERT_TRUE(ranged);
  TEST_ASSERT_EQUAL_STRING(episodeBody(10).c_str(), w.file(kNewestPath).c_str());
}

void test_server_without_range_restarts() {
  World w;
  w.fetcher.resources["https://example.org/e10.mp3"].supportsRange = false;
  w.fetcher.cutUrl = "https://example.org/e10.mp3";
  w.fetcher.cutAfter = 14;
  w.run();
  TEST_ASSERT_EQUAL(14, w.files.size(std::string(kNewestPath) + ".part"));
  w.run();
  TEST_ASSERT_EQUAL_STRING(episodeBody(10).c_str(), w.file(kNewestPath).c_str());
}

void test_304_keeps_state() {
  World w;
  w.run();
  w.fetcher.resources[kFeedUrl].body = "<rss><channel><title>Kaputt</title></channel></rss>";
  w.run();
  PodcastState s = w.state();
  TEST_ASSERT_EQUAL_STRING("Testfunk", s.title.c_str());
  TEST_ASSERT_EQUAL(5, s.episodes.size());
}

void test_low_space_stops_downloads() {
  World w;
  w.files.free = kMinFreeBytes - 1;
  SyncProgress done = w.run();
  TEST_ASSERT_EQUAL(0, done.newEpisodes);
  TEST_ASSERT_TRUE(done.cardFull);
  TEST_ASSERT_FALSE(w.files.exists(kNewestPath));
  PodcastState s = w.state();
  TEST_ASSERT_EQUAL(static_cast<int>(EpisodeState::Requested), static_cast<int>(s.episodes[0].state));
}

void test_cancel_stops_between_chunks() {
  World w;
  w.fetcher.cancelAfterFirstChunk = &w.cancel;
  SyncProgress done = w.run();
  TEST_ASSERT_EQUAL(static_cast<int>(SyncProgress::Phase::Cancelled), static_cast<int>(done.phase));
  TEST_ASSERT_FALSE(w.files.exists(kNewestPath));
}

void test_failed_feed_is_counted_and_others_go_on() {
  World w;
  PodcastSync sync(w.files, w.fetcher);
  SyncProgress done =
      sync.run({"https://nowhere.example/feed", kFeedUrl}, 1793613600, w.cancel, [](const SyncProgress &) {});
  TEST_ASSERT_EQUAL(1, done.failedFeeds);
  TEST_ASSERT_EQUAL(1, done.newEpisodes);
}

void test_played_episode_is_deleted_after_five_days() {
  World w;
  w.run();
  PodcastState s = w.state();
  markPlayed(s.episodes[0], 1793613600);
  AtomicStateStore(w.files).save(stateFileName(kFeedUrl), s);
  PodcastSync sync(w.files, w.fetcher);
  sync.run({kFeedUrl}, 1793613600 + 5 * 86400 + 1, w.cancel, [](const SyncProgress &) {});
  TEST_ASSERT_FALSE(w.files.exists(kNewestPath));
  TEST_ASSERT_EQUAL(static_cast<int>(EpisodeState::Listed), static_cast<int>(w.state().episodes[0].state));
}

void test_unsubscribed_feed_only_expires() {
  World w;
  w.run();
  w.fetcher.urls.clear();
  PodcastSync sync(w.files, w.fetcher);
  sync.run({}, 1793613600, w.cancel, [](const SyncProgress &) {});
  TEST_ASSERT_EQUAL(0, w.fetcher.urls.size());
  TEST_ASSERT_TRUE(w.files.exists(kNewestPath));
}

void test_reading_a_large_feed_reports_its_bytes() {
  World w;
  std::string big = feedXml(5);
  big.insert(big.find("<item>"), "<description>" + std::string(300 * 1024, 'x') + "</description>");
  w.fetcher.resources[kFeedUrl] = Resource{big, "\"v1\""};
  PodcastSync sync(w.files, w.fetcher);
  std::vector<uint64_t> feedBytes;
  sync.run({kFeedUrl}, 1793613600, w.cancel, [&](const SyncProgress &p) {
    if (p.phase == SyncProgress::Phase::Feeds) feedBytes.push_back(p.bytes);
  });
  TEST_ASSERT_TRUE(feedBytes.size() >= 4);
  TEST_ASSERT_TRUE(feedBytes.back() >= 256 * 1024);
}

void test_clock_comes_from_the_feed_server() {
  World w;
  w.fetcher.resources[kFeedUrl].dateUnix = 1793613600;
  PodcastSync sync(w.files, w.fetcher);
  sync.run({kFeedUrl}, 0, w.cancel, [](const SyncProgress &) {});
  TEST_ASSERT_EQUAL_INT64(1793613600, sync.nowUnix());
}

void test_without_any_clock_nothing_is_deleted() {
  World w;
  w.run();
  PodcastState s = w.state();
  markPlayed(s.episodes[0], 1793613600);
  AtomicStateStore(w.files).save(stateFileName(kFeedUrl), s);
  PodcastSync sync(w.files, w.fetcher);
  sync.run({kFeedUrl}, 0, w.cancel, [](const SyncProgress &) {});
  TEST_ASSERT_EQUAL_INT64(0, sync.nowUnix());
  TEST_ASSERT_TRUE(w.files.exists(kNewestPath));
}

void test_progress_counts_feeds_and_episodes() {
  World w;
  PodcastSync sync(w.files, w.fetcher);
  std::vector<SyncProgress> seen;
  sync.run({"https://nowhere.example/feed", kFeedUrl}, 1793613600, w.cancel,
           [&](const SyncProgress &p) { seen.push_back(p); });
  bool sawSecondFeed = false, sawJob = false;
  for (const auto &p : seen) {
    if (p.phase == SyncProgress::Phase::Feeds && p.feedIndex == 2) {
      TEST_ASSERT_EQUAL(2, p.feedCount);
      sawSecondFeed = true;
      // The fake server announces the feed's size.
      if (p.bytes > 0) TEST_ASSERT_EQUAL(feedXml(5).size(), p.total);
    }
    if (p.phase == SyncProgress::Phase::Downloading && !p.episode.empty()) {
      TEST_ASSERT_EQUAL(1, p.jobIndex);
      TEST_ASSERT_EQUAL(1, p.jobCount);
      sawJob = true;
    }
  }
  TEST_ASSERT_TRUE(sawSecondFeed);
  TEST_ASSERT_TRUE(sawJob);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_new_feed_loads_its_newest_episode);
  RUN_TEST(test_interrupted_download_resumes);
  RUN_TEST(test_server_without_range_restarts);
  RUN_TEST(test_304_keeps_state);
  RUN_TEST(test_low_space_stops_downloads);
  RUN_TEST(test_cancel_stops_between_chunks);
  RUN_TEST(test_failed_feed_is_counted_and_others_go_on);
  RUN_TEST(test_played_episode_is_deleted_after_five_days);
  RUN_TEST(test_unsubscribed_feed_only_expires);
  RUN_TEST(test_reading_a_large_feed_reports_its_bytes);
  RUN_TEST(test_progress_counts_feeds_and_episodes);
  RUN_TEST(test_clock_comes_from_the_feed_server);
  RUN_TEST(test_without_any_clock_nothing_is_deleted);
  return UNITY_END();
}
