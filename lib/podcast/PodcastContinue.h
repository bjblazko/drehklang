#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include "KeyValueStore.h"
#include "PodcastLibrary.h"
#include "PodcastState.h"

namespace drehklang::podcast {

// Which episode plays after one ends, when the user wants that.
//
// Where playing started decides the scope: from a podcast's list the next
// one comes from the same podcast; from New it may come from any podcast,
// by date. The order is the user's: Newer catches up (oldest first, then
// the next newer one), Older starts at the newest and goes back. Played
// and unloaded episodes are passed over.

enum class ContinueScope : uint8_t { Feed, New };
enum class ContinueOrder : uint8_t { Newer, Older };

// Finds the episode after `current` (which may itself be played by now).
// False when there is none, or `current` is not in `states`.
inline bool nextEpisode(const std::vector<PodcastState> &states, EpisodeLocation current,
                        ContinueScope scope, ContinueOrder order, EpisodeLocation &out) {
  if (current.podcast >= states.size() || current.episode >= states[current.podcast].episodes.size()) {
    return false;
  }
  // The candidates, newest first; `current` among them to step from.
  std::vector<EpisodeLocation> line;
  const auto take = [&](size_t p) {
    const auto &episodes = states[p].episodes;
    for (size_t e = 0; e < episodes.size(); ++e) {
      const bool isCurrent = p == current.podcast && e == current.episode;
      const bool waiting = episodes[e].state == EpisodeState::Downloaded && !episodes[e].filePath.empty();
      if (isCurrent || waiting) line.push_back(EpisodeLocation{p, e});
    }
  };
  if (scope == ContinueScope::Feed) {
    take(current.podcast);
  } else {
    for (size_t p = 0; p < states.size(); ++p) take(p);
    std::stable_sort(line.begin(), line.end(), [&](const EpisodeLocation &a, const EpisodeLocation &b) {
      return states[a.podcast].episodes[a.episode].publishedUnix >
             states[b.podcast].episodes[b.episode].publishedUnix;
    });
  }
  size_t at = 0;
  while (line[at].podcast != current.podcast || line[at].episode != current.episode) ++at;
  if (order == ContinueOrder::Older) {
    if (at + 1 >= line.size()) return false;
    out = line[at + 1];
  } else {
    if (at == 0) return false;
    out = line[at - 1];
  }
  return true;
}

// The two settings, kept in NVS. On and Newer until changed.
class ContinueSetting {
 public:
  static constexpr const char *kEnabledKey = "podnext";
  static constexpr const char *kOrderKey = "podorder";

  explicit ContinueSetting(playback::KeyValueStore &store) : store_(store) {}

  void begin() {
    uint8_t stored = 0;
    if (store_.getU8(kEnabledKey, stored)) enabled_ = stored != 0;
    if (store_.getU8(kOrderKey, stored)) order_ = stored ? ContinueOrder::Older : ContinueOrder::Newer;
  }

  bool enabled() const { return enabled_; }
  ContinueOrder order() const { return order_; }

  void setEnabled(bool enabled) {
    enabled_ = enabled;
    store_.setU8(kEnabledKey, enabled ? 1 : 0);
  }
  void setOrder(ContinueOrder order) {
    order_ = order;
    store_.setU8(kOrderKey, order == ContinueOrder::Older ? 1 : 0);
  }

 private:
  playback::KeyValueStore &store_;
  bool enabled_ = true;
  ContinueOrder order_ = ContinueOrder::Newer;
};

}  // namespace drehklang::podcast
