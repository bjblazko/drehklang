#pragma once

#include <cstdint>
#include <string>

#include "PodcastLibrary.h"
#include "PodcastRules.h"

namespace drehklang::podcast {

// What the player is doing, as the keeper needs it.
struct PlaybackView {
  std::string path;
  uint32_t filePosition = 0;
  uint32_t elapsedSeconds = 0;
  bool playing = false;
};

// Remembers where each podcast episode was left, in its podcast's state
// file: like BookmarkKeeper for audiobooks, it samples the player and
// writes only now and then (every kSaveIntervalMs while playing, at once on
// a pause), because there is no shutdown signal and SD writes are not free.
// An episode heard to the end is marked played -- the five days until it
// is deleted start then.
class EpisodePositionKeeper {
 public:
  static constexpr uint32_t kSaveIntervalMs = 30000;

  explicit EpisodePositionKeeper(PodcastLibrary &library) : library_(library) {}

  void tick(uint32_t nowMs, const PlaybackView &view) {
    EpisodeLocation at;
    if (!library_.find(view.path, at)) {
      wasPlaying_ = false;
      return;
    }
    Episode &episode = library_.episode(at);
    if (episode.state != EpisodeState::Downloaded) return;  // Played: the end already counted.
    const bool paused = wasPlaying_ && !view.playing;
    wasPlaying_ = view.playing;
    if (!view.playing && !paused) return;
    if (!timing_) {
      timing_ = true;
      lastSaveMs_ = nowMs;
    }
    episode.filePosition = view.filePosition;
    episode.elapsedSeconds = view.elapsedSeconds;
    if (paused || nowMs - lastSaveMs_ >= kSaveIntervalMs) {
      library_.save(at.podcast);
      lastSaveMs_ = nowMs;
    }
  }

  // The player reached the end of `path`. `nowUnix` 0: the clock is
  // unknown, and the next session stamps the time.
  void trackFinished(const std::string &path, int64_t nowUnix) {
    EpisodeLocation at;
    if (!library_.find(path, at)) return;
    markPlayed(library_.episode(at), nowUnix);
    library_.save(at.podcast);
    wasPlaying_ = false;
  }

 private:
  PodcastLibrary &library_;
  bool wasPlaying_ = false;
  bool timing_ = false;
  uint32_t lastSaveMs_ = 0;
};

}  // namespace drehklang::podcast
