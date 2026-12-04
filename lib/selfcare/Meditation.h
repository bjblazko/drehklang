#pragma once

// Ported from Hüpattl! Kanso (github.com/bjblazko/kanso, Apache-2.0,
// Copyright 2026 The Hüpattl! Kanso Authors), web/static/js/meditation-plan.js, meditation.js, meditation-clips.js:
// rewritten in C++ for the device; see THIRD-PARTY.md.

// A guided meditation as kanso plays it (meditation.js, meditation-plan.js):
// the bowl, then every spoken line with its pause, the pauses stretched so
// the whole fills the meditation's minutes, and a closing bowl unless the
// meditation is for falling asleep. The lines are kanso's clips (24 kHz
// mono), handed over by a ClipSource that has them in memory already.

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Bowl.h"

namespace drehklang::selfcare {

// The time the bowl has before the first line and after the last.
constexpr float kBell = 8.0f;

struct Plan {
  std::vector<float> starts;  // each line's start, seconds after the start
  float endBell = 0;
  float total = 0;
};

// meditation-plan.js plan(): the time the minutes leave over is shared
// out among the pauses in proportion to their written length.
Plan plan(const std::vector<float> &durations, const std::vector<float> &pauses, int minutes, float bell);

struct MeditationInfo {
  std::string id, group;
  int minutes = 0;
  bool quietEnd = false;
  std::array<std::string, 2> title;  // de, en
  std::vector<float> pauses;         // one per line
};

// Where the spoken lines come from. Called on the audio task: it hands out
// what is already in memory, or false (not loaded, or the file is gone --
// that line is then silent).
class ClipSource {
 public:
  virtual ~ClipSource() = default;
  virtual bool clip(size_t line, const int16_t *&pcm, size_t &frames) = 0;
};

class MeditationPlayer {
 public:
  static constexpr uint32_t kClipRate = 24000;

  // `clipSeconds`: each line's length, for the plan.
  MeditationPlayer(const MeditationInfo &info, std::vector<float> clipSeconds, ClipSource &clips);

  void render(float *left, float *right, size_t frames);
  float elapsed() const { return static_cast<float>(t_) / kSampleRate; }
  float total() const { return plan_.total; }
  bool done() const { return t_ >= totalSamples_; }

 private:
  Plan plan_;
  ClipSource &clips_;
  std::unique_ptr<Bowl> opening_, closing_;
  uint32_t t_ = 0, endBellAt_ = 0, totalSamples_ = 0;
  std::vector<uint32_t> startAt_;
  size_t nextLine_ = 0;
  const int16_t *pcm_ = nullptr;
  size_t frames_ = 0;
  float position_ = 0;  // in the current clip, in its own samples
  // The bowls' block, here rather than on the stack: the device renders
  // on a task with 4 KB of it.
  std::vector<float> work_;
};

}  // namespace drehklang::selfcare
