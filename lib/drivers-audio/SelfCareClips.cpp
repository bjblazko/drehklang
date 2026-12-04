#include "SelfCareClips.h"

#include <SD_MMC.h>

#include "WavInfo.h"

namespace drehklang::drivers {

bool SelfCareClips::prepare(const selfcare::MeditationInfo &meditation, const std::string &voice, int language) {
  release();
  paths_.clear();
  info_.clear();
  seconds_.clear();
  for (size_t line = 0; line < meditation.pauses.size(); ++line) {
    const std::string path = selfcare::clipPath(voice, language, meditation.id, line);
    fs::File file = SD_MMC.open(path.c_str());
    if (!file) return false;
    uint8_t header[128];
    const size_t got = file.read(header, sizeof(header));
    selfcare::WavInfo info;
    if (!selfcare::parseWavHeader(header, got, info) || info.rate != selfcare::MeditationPlayer::kClipRate) {
      return false;
    }
    paths_.push_back(path);
    info_.push_back(info);
    seconds_.push_back(info.seconds());
  }
  // The first two now, before the meditation starts.
  load(slots_[0], 0);
  if (paths_.size() > 1) load(slots_[1], 1);
  return true;
}

bool SelfCareClips::load(Slot &slot, size_t line) {
  slot.line.store(-1, std::memory_order_release);
  fs::File file = SD_MMC.open(paths_[line].c_str());
  if (!file || !file.seek(info_[line].dataOffset)) return false;
  try {
    slot.pcm.resize(info_[line].dataBytes / 2);
  } catch (const std::bad_alloc &) {
    slot.pcm.clear();
    return false;
  }
  const size_t want = slot.pcm.size() * 2;
  if (file.read(reinterpret_cast<uint8_t *>(slot.pcm.data()), want) != want) return false;
  slot.line.store(static_cast<int>(line), std::memory_order_release);
  return true;
}

void SelfCareClips::pump() {
  if (paths_.empty()) return;
  const int playing = playing_.load(std::memory_order_acquire);
  const int next = playing + 1;
  if (next < 0 || next >= static_cast<int>(paths_.size()) || next == failed_) return;
  for (auto &slot : slots_) {
    if (slot.line.load(std::memory_order_acquire) == next) return;
  }
  // A slot whose line is over (or empty): never the one playing.
  for (auto &slot : slots_) {
    const int line = slot.line.load(std::memory_order_acquire);
    if (line < playing) {
      // A cut file or a pulled card: that line stays silent, and the card
      // is not asked again on every pass of the loop.
      if (!load(slot, static_cast<size_t>(next))) failed_ = next;
      return;
    }
  }
}

void SelfCareClips::release() {
  playing_.store(-1, std::memory_order_release);
  failed_ = -1;
  for (auto &slot : slots_) {
    slot.line.store(-1, std::memory_order_release);
    std::vector<int16_t>().swap(slot.pcm);
  }
}

bool SelfCareClips::clip(size_t line, const int16_t *&pcm, size_t &frames) {
  for (auto &slot : slots_) {
    if (slot.line.load(std::memory_order_acquire) == static_cast<int>(line)) {
      pcm = slot.pcm.data();
      frames = slot.pcm.size();
      playing_.store(static_cast<int>(line), std::memory_order_release);
      return true;
    }
  }
  // Not loaded in time (or gone): this line passes in silence, the next
  // one is fetched anyway.
  playing_.store(static_cast<int>(line), std::memory_order_release);
  return false;
}

}  // namespace drehklang::drivers
