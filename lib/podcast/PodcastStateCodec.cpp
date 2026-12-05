#include "ByteCodec.h"
#include "PodcastState.h"

namespace drehklang::podcast {

namespace {

constexpr uint8_t kVersion = 1;
// Sanity bound: no feed lists this many episodes; a larger count is a
// corrupt record, not a reason to allocate.
constexpr uint32_t kMaxEpisodes = 20000;

void writeEpisode(ByteWriter &w, const Episode &e) {
  w.str(e.guid);
  w.str(e.title);
  w.str(e.url);
  w.str(e.filePath);
  w.str(e.mimeType);
  w.i64(e.publishedUnix);
  w.u64(e.lengthBytes);
  w.u32(e.durationSeconds);
  w.u8(static_cast<uint8_t>(e.state));
  w.u32(e.filePosition);
  w.u32(e.elapsedSeconds);
  w.i64(e.playedAtUnix);
}

bool readEpisode(ByteReader &r, Episode &e) {
  e.guid = r.str();
  e.title = r.str();
  e.url = r.str();
  e.filePath = r.str();
  e.mimeType = r.str();
  e.publishedUnix = r.i64();
  e.lengthBytes = r.u64();
  e.durationSeconds = r.u32();
  uint8_t state = r.u8();
  if (state > static_cast<uint8_t>(EpisodeState::Played)) return false;
  e.state = static_cast<EpisodeState>(state);
  e.filePosition = r.u32();
  e.elapsedSeconds = r.u32();
  e.playedAtUnix = r.i64();
  return r.ok();
}

}  // namespace

std::vector<uint8_t> encodeState(const PodcastState &s) {
  // The exact size, reserved once: each string is a 4-byte length and its
  // bytes; an episode's numbers take 37 bytes.
  size_t size = 4 + 5 * 4 + s.feedUrl.size() + s.title.size() + s.imageUrl.size() + s.etag.size() +
                s.lastModified.size() + 8 + 1 + 4;
  for (const auto &e : s.episodes) {
    size += 5 * 4 + e.guid.size() + e.title.size() + e.url.size() + e.filePath.size() + e.mimeType.size() + 37;
  }
  ByteWriter w;
  w.reserve(size);
  w.u8('D');
  w.u8('K');
  w.u8('P');
  w.u8(kVersion);
  w.str(s.feedUrl);
  w.str(s.title);
  w.str(s.imageUrl);
  w.str(s.etag);
  w.str(s.lastModified);
  w.i64(s.newestSeenUnix);
  w.u8(s.seenBefore ? 1 : 0);
  w.u32(static_cast<uint32_t>(s.episodes.size()));
  for (const auto &e : s.episodes) writeEpisode(w, e);
  return w.take();
}

bool decodeState(const std::vector<uint8_t> &bytes, PodcastState &out) {
  ByteReader r(bytes);
  if (r.u8() != 'D' || r.u8() != 'K' || r.u8() != 'P' || r.u8() != kVersion) return false;
  PodcastState s;
  s.feedUrl = r.str();
  s.title = r.str();
  s.imageUrl = r.str();
  s.etag = r.str();
  s.lastModified = r.str();
  s.newestSeenUnix = r.i64();
  s.seenBefore = r.u8() != 0;
  uint32_t count = r.u32();
  if (!r.ok() || count > kMaxEpisodes) return false;
  s.episodes.resize(count);
  for (auto &e : s.episodes) {
    if (!readEpisode(r, e)) return false;
  }
  if (!r.ok() || !r.atEnd()) return false;
  out = std::move(s);
  return true;
}

}  // namespace drehklang::podcast
