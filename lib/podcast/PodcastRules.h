#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "PodcastState.h"
#include "RssParser.h"

namespace drehklang::podcast {

// What a session loads, deletes, and what the user's taps change -- the
// rules of docs/superpowers/specs/2026-11-30-podcasts-design.md, without
// any I/O.

inline constexpr int kMaxNewPerFeed = 3;
inline constexpr int64_t kKeepPlayedSeconds = 5 * 86400;

// Brings a feed's latest listing into its state: matched by guid, new
// items arrive as Listed, known ones keep state, position and file path.
// An episode that left the feed is kept only while it has a file.
// Newest first afterwards.
void mergeFeed(PodcastState &state, const FeedChannel &channel, const std::vector<FeedItem> &items);

struct DownloadJob {
  std::string feedUrl, guid, url, targetPath;
  uint64_t expectedBytes = 0;
  int64_t publishedUnix = 0;
};

// Marks what is due as Requested -- a feed's newest episode the first time
// it is seen, later up to kMaxNewPerFeed episodes newer than the newest it
// had before -- and returns every Requested episode, newest first. Being
// Requested is what makes a download that was cut short come back.
std::vector<DownloadJob> chooseDownloads(std::vector<PodcastState> &states);

// Episodes played more than kKeepPlayedSeconds ago go back to Listed;
// returns their files for deletion. With nowUnix == 0 (clock unknown)
// nothing happens; a Played episode without a time gets nowUnix.
// `changed` (if given) says whether the state needs saving.
std::vector<std::string> expire(PodcastState &state, int64_t nowUnix, bool *changed = nullptr);

void markPlayed(Episode &episode, int64_t nowUnix);
void markUnplayed(Episode &episode);
// Listed <-> Requested; nothing for an episode that is on the card.
void toggleRequested(Episode &episode);

struct EpisodeRef {
  const PodcastState *podcast = nullptr;
  const Episode *episode = nullptr;
};

// "2 Nov 2026" (UTC); "" for an unknown date.
std::string listDate(int64_t unixSeconds);

// An episode's second line in a list: its date and, in words, where it
// stands -- "2 Nov 2026 · 21 min", "· 11 min left", "· not loaded",
// "· queued", "· played".
std::string episodeLine(const Episode &episode);

// Every unplayed episode that is on the card or queued for it, of every
// podcast, newest first -- a new episode shows here before it is loaded.
std::vector<EpisodeRef> newEpisodes(const std::vector<PodcastState> &states);

}  // namespace drehklang::podcast
