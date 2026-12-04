#pragma once

// Where a meditation clip's samples start. The import script's ffmpeg
// writes a LIST chunk between fmt and data, so the data is not at byte 44.
// Only what the clips are: PCM, 16 bit, mono.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace drehklang::selfcare {

struct WavInfo {
  uint32_t rate = 0;
  uint32_t dataOffset = 0;
  uint32_t dataBytes = 0;
  float seconds() const { return rate ? static_cast<float>(dataBytes) / 2 / rate : 0; }
};

// Reads the chunks in the first `size` bytes of a file (128 are plenty).
inline bool parseWavHeader(const uint8_t *h, size_t size, WavInfo &out) {
  auto u32 = [h](size_t at) {
    return static_cast<uint32_t>(h[at]) | static_cast<uint32_t>(h[at + 1]) << 8 |
           static_cast<uint32_t>(h[at + 2]) << 16 | static_cast<uint32_t>(h[at + 3]) << 24;
  };
  auto u16 = [h](size_t at) { return static_cast<uint16_t>(h[at] | h[at + 1] << 8); };
  if (size < 12 || std::memcmp(h, "RIFF", 4) != 0 || std::memcmp(h + 8, "WAVE", 4) != 0) return false;
  bool format = false;
  for (size_t at = 12; at + 8 <= size;) {
    const uint32_t length = u32(at + 4);
    if (std::memcmp(h + at, "fmt ", 4) == 0) {
      if (at + 8 + 16 > size) return false;
      // PCM, mono, 16 bit.
      if (u16(at + 8) != 1 || u16(at + 10) != 1 || u16(at + 22) != 16) return false;
      out.rate = u32(at + 12);
      format = true;
    } else if (std::memcmp(h + at, "data", 4) == 0) {
      if (!format) return false;
      out.dataOffset = static_cast<uint32_t>(at + 8);
      out.dataBytes = length;
      return true;
    }
    // A length past what was read ends the walk (a corrupt one would wrap
    // the sum back onto this very chunk, for ever).
    if (length > size - at - 8) return false;
    at += 8 + static_cast<size_t>(length) + (length & 1);
  }
  return false;
}

}  // namespace drehklang::selfcare
