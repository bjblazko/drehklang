#include "PodcastRules.h"

#include <algorithm>
#include <unordered_map>

#include "EpisodeFileName.h"

namespace drehklang::podcast {

namespace {

bool newerFirst(const Episode &a, const Episode &b) { return a.publishedUnix > b.publishedUnix; }

void takeFeedFields(Episode &episode, const FeedItem &item) {
  episode.title = item.title;
  episode.url = item.enclosureUrl;
  episode.mimeType = item.mimeType;
  episode.publishedUnix = item.publishedUnix;
  episode.lengthBytes = item.lengthBytes;
  episode.durationSeconds = item.durationSeconds;
}

// Marks episodes that became due as Requested.
void requestDue(PodcastState &state) {
  if (!state.seenBefore) {
    if (!state.episodes.empty() && state.episodes.front().state == EpisodeState::Listed) {
      state.episodes.front().state = EpisodeState::Requested;
    }
    state.seenBefore = true;
  } else {
    int taken = 0;
    for (auto &episode : state.episodes) {
      if (taken == kMaxNewPerFeed) break;
      if (episode.state == EpisodeState::Listed && episode.publishedUnix > state.newestSeenUnix) {
        episode.state = EpisodeState::Requested;
        ++taken;
      }
    }
  }
  for (const auto &episode : state.episodes) {
    state.newestSeenUnix = std::max(state.newestSeenUnix, episode.publishedUnix);
  }
}

}  // namespace

void mergeFeed(PodcastState &state, const FeedChannel &channel, const std::vector<FeedItem> &items) {
  if (!channel.title.empty()) state.title = channel.title;
  if (!channel.imageUrl.empty()) state.imageUrl = channel.imageUrl;
  std::unordered_map<std::string, size_t> known;
  for (size_t i = 0; i < state.episodes.size(); ++i) known.emplace(state.episodes[i].guid, i);
  std::vector<bool> listed(state.episodes.size(), false);
  std::vector<Episode> merged;
  merged.reserve(items.size());
  for (const auto &item : items) {
    auto it = known.find(item.guid);
    Episode episode;
    if (it != known.end()) {
      if (listed[it->second]) continue;  // A guid the feed repeats.
      listed[it->second] = true;
      episode = state.episodes[it->second];
    } else {
      episode.guid = item.guid;
      known.emplace(item.guid, state.episodes.size() + merged.size());
      listed.push_back(true);
    }
    takeFeedFields(episode, item);
    merged.push_back(std::move(episode));
  }
  for (size_t i = 0; i < state.episodes.size(); ++i) {
    if (!listed[i] && !state.episodes[i].filePath.empty()) merged.push_back(state.episodes[i]);
  }
  std::stable_sort(merged.begin(), merged.end(), newerFirst);
  state.episodes = std::move(merged);
}

std::vector<DownloadJob> chooseDownloads(std::vector<PodcastState> &states) {
  std::vector<DownloadJob> jobs;
  for (auto &state : states) {
    requestDue(state);
    for (const auto &episode : state.episodes) {
      if (episode.state != EpisodeState::Requested) continue;
      jobs.push_back(DownloadJob{state.feedUrl, episode.guid, episode.url,
                                 episodePath(state.title, episode.publishedUnix, episode.title,
                                             episode.url, episode.mimeType),
                                 episode.lengthBytes, episode.publishedUnix});
    }
  }
  std::stable_sort(jobs.begin(), jobs.end(),
                   [](const DownloadJob &a, const DownloadJob &b) { return a.publishedUnix > b.publishedUnix; });
  return jobs;
}

std::vector<std::string> expire(PodcastState &state, int64_t nowUnix, bool *changed) {
  std::vector<std::string> gone;
  if (changed) *changed = false;
  if (nowUnix == 0) return gone;
  for (auto &episode : state.episodes) {
    if (episode.state != EpisodeState::Played) continue;
    if (episode.playedAtUnix == 0) {
      episode.playedAtUnix = nowUnix;
      if (changed) *changed = true;
    } else if (nowUnix - episode.playedAtUnix > kKeepPlayedSeconds) {
      if (changed) *changed = true;
      if (!episode.filePath.empty()) gone.push_back(episode.filePath);
      episode.state = EpisodeState::Listed;
      episode.filePath.clear();
      episode.filePosition = 0;
      episode.elapsedSeconds = 0;
      episode.playedAtUnix = 0;
    }
  }
  return gone;
}

void markPlayed(Episode &episode, int64_t nowUnix) {
  episode.state = EpisodeState::Played;
  episode.playedAtUnix = nowUnix;
  episode.filePosition = 0;
  episode.elapsedSeconds = 0;
}

void markUnplayed(Episode &episode) {
  if (episode.state != EpisodeState::Played) return;
  episode.state = EpisodeState::Downloaded;
  episode.playedAtUnix = 0;
  episode.filePosition = 0;
  episode.elapsedSeconds = 0;
}

void toggleRequested(Episode &episode) {
  if (episode.state == EpisodeState::Listed) {
    episode.state = EpisodeState::Requested;
  } else if (episode.state == EpisodeState::Requested) {
    episode.state = EpisodeState::Listed;
  }
}

std::string listDate(int64_t unixSeconds) {
  if (unixSeconds <= 0) return "";
  static const char *kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                  "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  const std::string iso = isoDate(unixSeconds);  // YYYY-MM-DD
  const int month = std::stoi(iso.substr(5, 2));
  const int day = std::stoi(iso.substr(8, 2));
  return std::to_string(day) + " " + kMonths[month - 1] + " " + iso.substr(0, 4);
}

std::string episodeLine(const Episode &e) {
  std::string state;
  switch (e.state) {
    case EpisodeState::Listed: state = "not loaded"; break;
    case EpisodeState::Requested: state = "queued"; break;
    case EpisodeState::Played: state = "played"; break;
    case EpisodeState::Downloaded: {
      const auto minutesUp = [](uint32_t s) { return (s + 59) / 60; };
      if (e.durationSeconds == 0) break;
      if (e.elapsedSeconds > 0 && e.elapsedSeconds < e.durationSeconds) {
        state = std::to_string(minutesUp(e.durationSeconds - e.elapsedSeconds)) + " min left";
      } else {
        state = std::to_string(minutesUp(e.durationSeconds)) + " min";
      }
      break;
    }
  }
  const std::string date = listDate(e.publishedUnix);
  if (date.empty()) return state;
  if (state.empty()) return date;
  return date + " \xC2\xB7 " + state;
}

std::vector<EpisodeRef> newEpisodes(const std::vector<PodcastState> &states) {
  std::vector<EpisodeRef> refs;
  for (const auto &state : states) {
    for (const auto &episode : state.episodes) {
      if (episode.state == EpisodeState::Downloaded || episode.state == EpisodeState::Requested) {
        refs.push_back(EpisodeRef{&state, &episode});
      }
    }
  }
  std::stable_sort(refs.begin(), refs.end(), [](const EpisodeRef &a, const EpisodeRef &b) {
    return a.episode->publishedUnix > b.episode->publishedUnix;
  });
  return refs;
}

}  // namespace drehklang::podcast
