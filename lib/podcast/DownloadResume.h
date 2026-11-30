#pragma once

#include <cstdint>

namespace drehklang::podcast {

// How an episode download continues after a cut: the bytes already in its
// ".part" are asked for again with a Range header from where they end.

struct ResumeRequest {
  uint64_t fromByte = 0;  // 0: a plain GET, no Range header.
};

inline ResumeRequest planResume(uint64_t partBytes) { return ResumeRequest{partBytes}; }

enum class ResponseAction : uint8_t {
  AppendFromRange,  // 206: the server continues where the .part ends.
  RestartFromZero,  // 200: the server sends the whole file; truncate the .part.
  AlreadyComplete,  // 416 for a .part that is already whole.
  Fail,
};

// `expectedTotal` is the feed's enclosure length (0 when it gave none).
inline ResponseAction classify(int status, uint64_t partBytes, int64_t contentLength,
                               uint64_t expectedTotal) {
  (void)contentLength;
  if (status == 206) return ResponseAction::AppendFromRange;
  if (status == 200) return ResponseAction::RestartFromZero;
  if (status == 416 && partBytes > 0 && (expectedTotal == 0 || partBytes == expectedTotal)) {
    return ResponseAction::AlreadyComplete;
  }
  return ResponseAction::Fail;
}

// Whole when the announced length arrived, or -- without one -- when the
// server closed the connection cleanly after sending something.
inline bool isComplete(uint64_t bytes, int64_t contentLength, bool closedCleanly) {
  if (contentLength >= 0) return bytes == static_cast<uint64_t>(contentLength);
  return closedCleanly && bytes > 0;
}

}  // namespace drehklang::podcast
