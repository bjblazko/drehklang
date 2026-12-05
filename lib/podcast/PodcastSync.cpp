#include "PodcastSync.h"

#include <algorithm>
#include <memory>

#include "DownloadResume.h"
#include "FeedList.h"
#include "RssParser.h"

namespace drehklang::podcast {

namespace {

// Progress is reported at most once per this many downloaded bytes.
constexpr uint64_t kReportEveryBytes = 64 * 1024;

Episode *findEpisode(std::vector<PodcastState> &states, const DownloadJob &job, PodcastState **owner) {
  for (auto &state : states) {
    if (state.feedUrl != job.feedUrl) continue;
    for (auto &episode : state.episodes) {
      if (episode.guid == job.guid) {
        *owner = &state;
        return &episode;
      }
    }
  }
  return nullptr;
}

}  // namespace

SyncProgress PodcastSync::run(const std::vector<std::string> &feedUrls, int64_t nowUnix,
                              std::atomic<bool> &cancel, const std::function<void(const SyncProgress &)> &report) {
  progress_ = SyncProgress{};
  now_ = nowUnix;
  cancel_ = &cancel;
  report_ = &report;

  std::vector<PodcastState> others = store_.loadAll();
  std::vector<PodcastState> subscribed;
  for (const auto &url : feedUrls) {
    auto it = std::find_if(others.begin(), others.end(), [&](const PodcastState &s) {
      return normalizeFeedUrl(s.feedUrl) == normalizeFeedUrl(url);
    });
    PodcastState state;
    if (it != others.end()) {
      state = std::move(*it);
      others.erase(it);
    }
    state.feedUrl = url;
    subscribed.push_back(std::move(state));
  }

  progress_.feedCount = static_cast<uint16_t>(subscribed.size());
  tell(SyncProgress::Phase::Feeds);
  for (auto &state : subscribed) {
    if (cancel.load()) break;
    ++progress_.feedIndex;
    refreshFeed(state);
  }

  if (!cancel.load()) {
    // Only feeds that have been read at least once take part: a feed that
    // failed on its first try has no episodes to choose from anyway.
    std::vector<DownloadJob> jobs = chooseDownloads(subscribed);
    for (const auto &state : subscribed) {
      if (!state.episodes.empty()) save(state);
    }
    progress_.jobCount = static_cast<uint16_t>(jobs.size());
    tell(SyncProgress::Phase::Downloading);
    for (const auto &job : jobs) {
      if (cancel.load() || progress_.cardFull) break;
      ++progress_.jobIndex;
      download(job, subscribed);
    }
  }

  if (cancel.load()) {
    tell(SyncProgress::Phase::Cancelled);
    return progress_;
  }
  tell(SyncProgress::Phase::CleaningUp);
  for (auto &state : others) subscribed.push_back(std::move(state));
  cleanUp(subscribed);
  tell(SyncProgress::Phase::Done);
  return progress_;
}

void PodcastSync::refreshFeed(PodcastState &state) {
  progress_.podcast = state.title.empty() ? state.feedUrl : state.title;
  progress_.episode.clear();
  progress_.bytes = 0;
  progress_.total = 0;
  tell(SyncProgress::Phase::Feeds);
  uint64_t lastReport = 0;

  std::map<std::string, std::string> headers;
  if (!state.etag.empty()) headers["If-None-Match"] = state.etag;
  if (!state.lastModified.empty()) headers["If-Modified-Since"] = state.lastModified;

  std::vector<FeedItem> items;
  RssParser parser([&items](const FeedItem &item) { items.push_back(item); });
  const FetchResult result = fetcher_.get(
      state.feedUrl, headers,
      [this](const FetchResult &r) {
        if (now_ == 0 && r.dateUnix != 0) now_ = r.dateUnix;
        // Most feed servers say how big the feed is: then it shows as a share.
        if (r.status == 200 && r.contentLength > 0) progress_.total = static_cast<uint64_t>(r.contentLength);
        return r.status == 200;
      },
      [&](const uint8_t *data, size_t len) {
        parser.feed(reinterpret_cast<const char *>(data), len);
        // Some feeds carry every episode ever (megabytes): show it moving.
        progress_.bytes += len;
        if (progress_.bytes - lastReport >= kReportEveryBytes) {
          lastReport = progress_.bytes;
          tell(SyncProgress::Phase::Feeds);
        }
        return !cancel_->load();
      },
      *cancel_);
  parser.finish();

  if (result.status == 304) return;
  // The fetcher reports a clean end only when the announced length (or,
  // without one, the server's close) was reached.
  const bool whole = result.status == 200 && result.closedCleanly;
  if (!whole || (items.empty() && parser.channel().title.empty())) {
    ++progress_.failedFeeds;
    return;
  }
  mergeFeed(state, parser.channel(), items);
  state.etag = result.etag;
  state.lastModified = result.lastModified;
  save(state);
}

void PodcastSync::download(const DownloadJob &job, std::vector<PodcastState> &states) {
  PodcastState *owner = nullptr;
  Episode *episode = findEpisode(states, job, &owner);
  if (episode == nullptr) return;
  if (files_.freeBytes() < kMinFreeBytes) {
    progress_.cardFull = true;
    return;
  }
  progress_.podcast = owner->title;
  progress_.episode = episode->title;
  progress_.bytes = 0;
  progress_.total = job.expectedBytes;
  tell(SyncProgress::Phase::Downloading);

  const std::string part = job.targetPath + ".part";
  uint64_t partBytes = files_.exists(part) ? files_.size(part) : 0;
  std::map<std::string, std::string> headers;
  const ResumeRequest resume = planResume(partBytes);
  if (resume.fromByte > 0) headers["Range"] = "bytes=" + std::to_string(resume.fromByte) + "-";

  ResponseAction action = ResponseAction::Fail;
  std::unique_ptr<PartWriter> writer;
  uint64_t received = 0;
  uint64_t lastReport = 0;
  const FetchResult result = fetcher_.get(
      job.url, headers,
      [&](const FetchResult &r) {
        action = classify(r.status, partBytes, r.contentLength, job.expectedBytes);
        if (action == ResponseAction::AppendFromRange || action == ResponseAction::RestartFromZero) {
          if (action == ResponseAction::RestartFromZero) partBytes = 0;
          writer = files_.openPart(part, action == ResponseAction::AppendFromRange);
          return writer != nullptr;
        }
        return false;
      },
      [&](const uint8_t *data, size_t len) {
        if (!writer->write(data, len)) return false;
        received += len;
        progress_.bytes = partBytes + received;
        if (progress_.bytes - lastReport >= kReportEveryBytes) {
          lastReport = progress_.bytes;
          tell(SyncProgress::Phase::Downloading);
        }
        return !cancel_->load();
      },
      *cancel_);
  if (writer) writer->close();

  const bool complete = action == ResponseAction::AlreadyComplete ||
                        (writer && !cancel_->load() && isComplete(received, result.contentLength, result.closedCleanly));
  if (!complete) return;
  if (files_.exists(job.targetPath)) files_.remove(job.targetPath);
  if (!files_.rename(part, job.targetPath)) return;
  episode->state = EpisodeState::Downloaded;
  episode->filePath = job.targetPath;
  save(*owner);
  ++progress_.newEpisodes;
}

void PodcastSync::cleanUp(std::vector<PodcastState> &states) {
  for (auto &state : states) {
    // Not by encoding before and after: a feed with a thousand episodes is
    // hundreds of KB at once, and that is what ran out (2026-12-05).
    bool changed = false;
    for (const auto &path : expire(state, now_, &changed)) files_.remove(path);
    if (changed) save(state);
  }
}

void PodcastSync::save(const PodcastState &state) { store_.save(stateFileName(state.feedUrl), state); }

void PodcastSync::tell(SyncProgress::Phase phase) {
  progress_.phase = phase;
  (*report_)(progress_);
}

}  // namespace drehklang::podcast
