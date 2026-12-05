#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "ByteCodec.h"

namespace drehklang::podcast {

// Stored values: append-only.
// Stored: append only.
enum class SessionOutcome : uint8_t { Done = 0, NoNetwork = 1, Cancelled = 2, NoMemory = 3 };

// What a podcast session leaves for the boot after its restart: how it
// went, and whether the display was dark (it stays dark then). Kept in NVS
// under kSessionRecordKey and removed once the boot has read it.
struct SessionRecord {
  SessionOutcome outcome = SessionOutcome::Done;
  bool displayWasDark = false;
  bool cardFull = false;
  uint16_t newEpisodes = 0;
  uint16_t failedFeeds = 0;
};

inline constexpr const char *kSessionRecordKey = "podsess";

inline std::vector<uint8_t> encode(const SessionRecord &r) {
  ByteWriter w;
  w.u8(1);
  w.u8(static_cast<uint8_t>(r.outcome));
  w.u8(static_cast<uint8_t>((r.displayWasDark ? 1 : 0) | (r.cardFull ? 2 : 0)));
  w.u32(r.newEpisodes);
  w.u32(r.failedFeeds);
  return w.take();
}

inline std::optional<SessionRecord> decodeSessionRecord(const std::vector<uint8_t> &bytes) {
  ByteReader r(bytes);
  if (r.u8() != 1) return std::nullopt;
  SessionRecord out;
  const uint8_t outcome = r.u8();
  if (outcome > static_cast<uint8_t>(SessionOutcome::NoMemory)) return std::nullopt;
  out.outcome = static_cast<SessionOutcome>(outcome);
  const uint8_t flags = r.u8();
  out.displayWasDark = (flags & 1) != 0;
  out.cardFull = (flags & 2) != 0;
  out.newEpisodes = static_cast<uint16_t>(r.u32());
  out.failedFeeds = static_cast<uint16_t>(r.u32());
  if (!r.ok() || !r.atEnd()) return std::nullopt;
  return out;
}

// The one line shown after the restart.
inline std::string sessionMessage(const SessionRecord &r) {
  switch (r.outcome) {
    case SessionOutcome::NoNetwork: return "WLAN not reachable";
    case SessionOutcome::Cancelled: return "Podcast update stopped";
    case SessionOutcome::NoMemory: return "Podcast update ran out of memory";
    case SessionOutcome::Done: break;
  }
  if (r.cardFull) return "SD card full";
  if (r.newEpisodes == 0) return "No new episodes";
  if (r.newEpisodes == 1) return "1 new episode";
  return std::to_string(r.newEpisodes) + " new episodes";
}

}  // namespace drehklang::podcast
