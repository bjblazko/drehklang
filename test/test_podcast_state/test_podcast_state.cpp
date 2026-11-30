#include <unity.h>

#include <map>
#include <string>

#include "PodcastState.h"
#include "StateFiles.h"

using namespace drehklang::podcast;

void setUp() {}
void tearDown() {}

namespace {

class FakeFiles : public Files {
 public:
  std::map<std::string, std::vector<uint8_t>> files;
  int failRenames = 0;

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
    if (failRenames > 0) {
      --failRenames;
      return false;
    }
    if (!files.count(from) || files.count(to)) return false;
    files[to] = files[from];
    files.erase(from);
    return true;
  }
  bool exists(const std::string &path) override { return files.count(path) > 0; }
  std::vector<std::string> list(const std::string &dir) override {
    std::vector<std::string> names;
    for (const auto &entry : files) {
      if (entry.first.rfind(dir + "/", 0) == 0) names.push_back(entry.first.substr(dir.size() + 1));
    }
    return names;
  }
  uint64_t freeBytes() override { return 1ull << 40; }
  uint64_t size(const std::string &path) override {
    auto it = files.find(path);
    return it == files.end() ? 0 : it->second.size();
  }
};

PodcastState sample(int episodes) {
  PodcastState state;
  state.feedUrl = "https://example.org/feed";
  state.title = "Größenwahn & Söhne";
  state.imageUrl = "https://example.org/c.jpg";
  state.etag = "\"abc\"";
  state.lastModified = "Mon, 02 Nov 2026 10:00:00 GMT";
  state.newestSeenUnix = 1793613600;
  state.seenBefore = true;
  for (int i = 0; i < episodes; ++i) {
    Episode e;
    e.guid = "guid-" + std::to_string(i);
    e.title = "Folge " + std::to_string(i) + ": Übermut";
    e.url = "https://example.org/" + std::to_string(i) + ".mp3";
    e.filePath = i % 2 ? "/Podcasts/G/x.mp3" : "";
    e.mimeType = "audio/mpeg";
    e.publishedUnix = 1793613600 - i * 86400;
    e.lengthBytes = 100000000ull + i;
    e.durationSeconds = 3600 + i;
    e.state = static_cast<EpisodeState>(i % 4);
    e.filePosition = 4000 * i;
    e.elapsedSeconds = i;
    e.playedAtUnix = i % 4 == 3 ? 1793613600 : 0;
    state.episodes.push_back(e);
  }
  return state;
}

}  // namespace

void test_round_trip_keeps_every_field() {
  PodcastState in = sample(300);
  PodcastState out;
  TEST_ASSERT_TRUE(decodeState(encodeState(in), out));
  TEST_ASSERT_EQUAL_STRING(in.title.c_str(), out.title.c_str());
  TEST_ASSERT_EQUAL_STRING(in.etag.c_str(), out.etag.c_str());
  TEST_ASSERT_EQUAL_STRING(in.lastModified.c_str(), out.lastModified.c_str());
  TEST_ASSERT_EQUAL_INT64(in.newestSeenUnix, out.newestSeenUnix);
  TEST_ASSERT_TRUE(out.seenBefore);
  TEST_ASSERT_EQUAL(300, out.episodes.size());
  const Episode &a = in.episodes[299];
  const Episode &b = out.episodes[299];
  TEST_ASSERT_EQUAL_STRING(a.guid.c_str(), b.guid.c_str());
  TEST_ASSERT_EQUAL_STRING(a.title.c_str(), b.title.c_str());
  TEST_ASSERT_EQUAL_STRING(a.filePath.c_str(), b.filePath.c_str());
  TEST_ASSERT_EQUAL_UINT64(a.lengthBytes, b.lengthBytes);
  TEST_ASSERT_EQUAL(static_cast<int>(a.state), static_cast<int>(b.state));
  TEST_ASSERT_EQUAL(a.filePosition, b.filePosition);
  TEST_ASSERT_EQUAL_INT64(a.playedAtUnix, b.playedAtUnix);
}

void test_truncated_or_foreign_blob_is_rejected() {
  auto bytes = encodeState(sample(3));
  PodcastState out;
  auto cut = bytes;
  cut.resize(cut.size() - 5);
  TEST_ASSERT_FALSE(decodeState(cut, out));
  auto foreign = bytes;
  foreign[0] = 'X';
  TEST_ASSERT_FALSE(decodeState(foreign, out));
  auto badState = encodeState(sample(0));
  TEST_ASSERT_FALSE(decodeState({}, out));
}

void test_save_then_load() {
  FakeFiles files;
  AtomicStateStore store(files);
  TEST_ASSERT_TRUE(store.save("/drehklang/podcasts/a.pod", sample(2)));
  TEST_ASSERT_TRUE(store.save("/drehklang/podcasts/a.pod", sample(5)));
  PodcastState out;
  TEST_ASSERT_TRUE(store.load("/drehklang/podcasts/a.pod", out));
  TEST_ASSERT_EQUAL(5, out.episodes.size());
  TEST_ASSERT_FALSE(files.exists("/drehklang/podcasts/a.pod.tmp"));
}

void test_power_cut_after_remove_before_rename() {
  FakeFiles files;
  AtomicStateStore store(files);
  store.save("/drehklang/podcasts/a.pod", sample(2));
  files.failRenames = 1;  // The power goes after the old file is removed.
  store.save("/drehklang/podcasts/a.pod", sample(7));
  TEST_ASSERT_FALSE(files.exists("/drehklang/podcasts/a.pod"));
  PodcastState out;
  TEST_ASSERT_TRUE(store.load("/drehklang/podcasts/a.pod", out));
  TEST_ASSERT_EQUAL(7, out.episodes.size());
  // The next save cleans the leftover up.
  TEST_ASSERT_TRUE(store.save("/drehklang/podcasts/a.pod", out));
  TEST_ASSERT_TRUE(files.exists("/drehklang/podcasts/a.pod"));
  TEST_ASSERT_FALSE(files.exists("/drehklang/podcasts/a.pod.tmp"));
}

void test_load_all_reads_only_pod_files() {
  FakeFiles files;
  AtomicStateStore store(files);
  store.save("/drehklang/podcasts/a.pod", sample(1));
  store.save("/drehklang/podcasts/b.pod", sample(2));
  files.files["/drehklang/podcasts/notes.txt"] = {1, 2, 3};
  files.files["/drehklang/podcasts/c.pod.tmp"] = encodeState(sample(3));
  auto all = store.loadAll();
  TEST_ASSERT_EQUAL(3, all.size());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_round_trip_keeps_every_field);
  RUN_TEST(test_truncated_or_foreign_blob_is_rejected);
  RUN_TEST(test_save_then_load);
  RUN_TEST(test_power_cut_after_remove_before_rename);
  RUN_TEST(test_load_all_reads_only_pod_files);
  return UNITY_END();
}
