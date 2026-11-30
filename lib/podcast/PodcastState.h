#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace drehklang::podcast {

// Stored by value in the state files: append-only.
enum class EpisodeState : uint8_t { Listed = 0, Requested = 1, Downloaded = 2, Played = 3 };

// One episode of a subscribed podcast, as the device remembers it.
// `filePath` is where it was saved (kept even if the podcast renames
// itself). `playedAtUnix == 0` on a Played episode means the clock was
// unknown when it finished; the next session stamps it.
struct Episode {
  std::string guid, title, url, filePath, mimeType;
  int64_t publishedUnix = 0;
  uint64_t lengthBytes = 0;
  uint32_t durationSeconds = 0;
  EpisodeState state = EpisodeState::Listed;
  uint32_t filePosition = 0;
  uint32_t elapsedSeconds = 0;
  int64_t playedAtUnix = 0;
};

// One subscribed feed and every episode it lists, newest first.
struct PodcastState {
  std::string feedUrl, title, imageUrl, etag, lastModified;
  // The newest publication date the feed had at the last session: what
  // "a new episode" is measured against, so no clock is needed for it.
  int64_t newestSeenUnix = 0;
  // False until the first session chose its downloads: a feed seen for
  // the first time brings only its newest episode.
  bool seenBefore = false;
  std::vector<Episode> episodes;
};

std::vector<uint8_t> encodeState(const PodcastState &state);
// False (and `out` unspecified) for a truncated or foreign record.
bool decodeState(const std::vector<uint8_t> &bytes, PodcastState &out);

}  // namespace drehklang::podcast
