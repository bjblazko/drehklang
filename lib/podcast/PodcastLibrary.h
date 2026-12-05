#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "FeedList.h"
#include "PodcastState.h"
#include "StateFiles.h"

namespace drehklang::podcast {

struct EpisodeLocation {
  size_t podcast = 0;
  size_t episode = 0;
};

// Every subscribed podcast's state, read from the card once and kept for
// the screens and the position keeper; sorted by title. Changes go back to
// the card through save(). A session ends in a restart, so what it wrote
// is read fresh by the next boot; after the card was a USB drive,
// invalidate() reads it again.
class PodcastLibrary {
 public:
  explicit PodcastLibrary(Files &files) : store_(files) {}

  const std::vector<PodcastState> &states() {
    load();
    return states_;
  }
  void invalidate() { loaded_ = false; }
  // Gives the cached states' memory back -- before a session, which needs
  // the PSRAM and ends in a restart anyway.
  void release() {
    std::vector<PodcastState>().swap(states_);
    loaded_ = false;
  }

  bool find(const std::string &filePath, EpisodeLocation &out) {
    if (filePath.empty()) return false;
    load();
    for (size_t p = 0; p < states_.size(); ++p) {
      const auto &episodes = states_[p].episodes;
      for (size_t e = 0; e < episodes.size(); ++e) {
        if (episodes[e].filePath == filePath) {
          out = EpisodeLocation{p, e};
          return true;
        }
      }
    }
    return false;
  }

  Episode &episode(const EpisodeLocation &at) {
    load();
    return states_[at.podcast].episodes[at.episode];
  }

  void save(size_t podcast) {
    load();
    store_.save(stateFileName(states_[podcast].feedUrl), states_[podcast]);
  }

 private:
  void load() {
    if (loaded_) return;
    states_ = store_.loadAll();
    std::stable_sort(states_.begin(), states_.end(),
                     [](const PodcastState &a, const PodcastState &b) { return a.title < b.title; });
    loaded_ = true;
  }

  AtomicStateStore store_;
  std::vector<PodcastState> states_;
  bool loaded_ = false;
};

}  // namespace drehklang::podcast
