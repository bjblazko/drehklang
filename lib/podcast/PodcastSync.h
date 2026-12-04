#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "Fetcher.h"
#include "PodcastRules.h"
#include "StateFiles.h"

namespace drehklang::podcast {

// Below this much free space on the card, a session stops downloading.
inline constexpr uint64_t kMinFreeBytes = 1024ull * 1024 * 1024;

struct SyncProgress {
  enum class Phase : uint8_t { Connecting, Feeds, Downloading, CleaningUp, Done, NoNetwork, Cancelled };
  Phase phase = Phase::Connecting;
  std::string podcast, episode;
  uint64_t bytes = 0, total = 0;
  uint32_t kbPerSecond = 0;
  uint16_t newEpisodes = 0, failedFeeds = 0;
  // Which feed is being read, and which download is running, of how many
  // (1-based; 0 before the first). With `total` 0 a feed's size is unknown.
  uint16_t feedIndex = 0, feedCount = 0, jobIndex = 0, jobCount = 0;
  bool cardFull = false;
};

// One podcast session once the WLAN is up: read every feed, merge it into
// its state, download what is due, delete what was played long enough
// ago. Every state change is saved as soon as it happens, so a power cut
// at any point loses at most the episode in flight -- and that one
// continues from its ".part" next time. Feeds no longer subscribed are
// only cleaned up. No clock of its own: `nowUnix` may be 0 (unknown), in
// which case the first server Date header stands in for it.
class PodcastSync {
 public:
  PodcastSync(Files &files, Fetcher &fetcher) : files_(files), fetcher_(fetcher), store_(files) {}

  SyncProgress run(const std::vector<std::string> &feedUrls, int64_t nowUnix, std::atomic<bool> &cancel,
                   const std::function<void(const SyncProgress &)> &report);

  // The time the session went by; 0 if nothing knew it.
  int64_t nowUnix() const { return now_; }

 private:
  void refreshFeed(PodcastState &state);
  void download(const DownloadJob &job, std::vector<PodcastState> &states);
  void cleanUp(std::vector<PodcastState> &states);
  void save(const PodcastState &state);
  void tell(SyncProgress::Phase phase);

  Files &files_;
  Fetcher &fetcher_;
  AtomicStateStore store_;
  SyncProgress progress_;
  int64_t now_ = 0;
  std::atomic<bool> *cancel_ = nullptr;
  const std::function<void(const SyncProgress &)> *report_ = nullptr;
};

}  // namespace drehklang::podcast
