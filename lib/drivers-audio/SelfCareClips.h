#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "Catalogue.h"
#include "Meditation.h"
#include "WavInfo.h"

namespace drehklang::drivers {

// A meditation's spoken lines, from the card (/SelfCare/<voice>/<lang>/,
// scripts/selfcare/): the main loop loads ahead (pump()), the audio task
// only takes what is loaded (clip()). Two lines are kept -- the one
// playing and the next -- so a meditation never holds more than ~2 MB of
// PSRAM, and no SD read ever happens on the audio task (AGENTS.md).
class SelfCareClips : public selfcare::ClipSource {
 public:
  // Reads every clip's header for the plan; false if a clip is missing
  // or unreadable (the meditation is then not offered).
  bool prepare(const selfcare::MeditationInfo &meditation, const std::string &voice, int language);
  const std::vector<float> &seconds() const { return seconds_; }

  // Main loop: keeps the line after the one playing loaded, frees the
  // ones before it. Cheap when there is nothing to do.
  void pump();
  void release();

  // Audio task.
  bool clip(size_t line, const int16_t *&pcm, size_t &frames) override;

 private:
  struct Slot {
    std::atomic<int> line{-1};  // -1: empty; set after the samples are in
    std::vector<int16_t> pcm;
  };
  bool load(Slot &slot, size_t line);

  std::vector<std::string> paths_;
  std::vector<selfcare::WavInfo> info_;
  std::vector<float> seconds_;
  Slot slots_[3];
  std::atomic<int> playing_{-1};  // the line the audio task took last
  int failed_ = -1;               // a line that would not load: not tried again
};

}  // namespace drehklang::drivers
