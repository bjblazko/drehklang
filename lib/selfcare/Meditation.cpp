// Audio rendering: optimised for speed, not size (the firmware builds
// with -Os; measured on the device, docs/adr/0036).
#pragma GCC optimize("O2")

#include "Meditation.h"

#include <algorithm>
#include <numeric>

namespace drehklang::selfcare {

Plan plan(const std::vector<float> &durations, const std::vector<float> &pauses, int minutes, float bell) {
  const float written = std::accumulate(pauses.begin(), pauses.end(), 0.0f);
  const float own = std::accumulate(durations.begin(), durations.end(), 0.0f) + written + 2 * bell;
  const float stretch = written > 0 ? 1 + std::max(0.0f, minutes * 60.0f - own) / written : 1;
  Plan p;
  float at = bell;
  for (size_t i = 0; i < durations.size(); ++i) {
    p.starts.push_back(at);
    at += durations[i] + (i < pauses.size() ? pauses[i] : 0) * stretch;
  }
  p.endBell = at;
  p.total = at + bell;
  return p;
}

MeditationPlayer::MeditationPlayer(const MeditationInfo &info, std::vector<float> clipSeconds, ClipSource &clips)
    : plan_(plan(clipSeconds, info.pauses, info.minutes, kBell)), clips_(clips) {
  // Rings on softly under the first words (meditation.js schedule()).
  opening_ = std::make_unique<Bowl>(kBell * 1.75f, 1);
  // None to wake a sleeper.
  if (!info.quietEnd) closing_ = std::make_unique<Bowl>(kBell, 1);
  for (float s : plan_.starts) startAt_.push_back(static_cast<uint32_t>(s * kSampleRate));
  endBellAt_ = static_cast<uint32_t>(plan_.endBell * kSampleRate);
  totalSamples_ = static_cast<uint32_t>(plan_.total * kSampleRate);
  work_.assign(256, 0.0f);
}

void MeditationPlayer::render(float *left, float *right, size_t frames) {
  float *bowlL = work_.data(), *bowlR = work_.data() + 128;
  for (size_t done = 0; done < frames;) {
    const size_t n = std::min<size_t>(128, frames - done);
    for (size_t i = 0; i < n; ++i) left[done + i] = right[done + i] = 0;
    if (!opening_->done()) {
      opening_->render(bowlL, bowlR, n);
      for (size_t i = 0; i < n; ++i) {
        left[done + i] += bowlL[i];
        right[done + i] += bowlR[i];
      }
    }
    for (size_t i = 0; i < n; ++i) {
      const uint32_t t = t_ + static_cast<uint32_t>(i);
      // A line due now: take its clip, or let it pass in silence.
      while (nextLine_ < startAt_.size() && t >= startAt_[nextLine_]) {
        pcm_ = nullptr;
        frames_ = 0;
        position_ = 0;
        clips_.clip(nextLine_, pcm_, frames_);
        ++nextLine_;
      }
      if (pcm_ != nullptr) {
        const size_t at = static_cast<size_t>(position_);
        if (at + 1 < frames_) {
          const float frac = position_ - static_cast<float>(at);
          const float s = (pcm_[at] + (pcm_[at + 1] - pcm_[at]) * frac) / 32768.0f;
          left[done + i] += s;
          right[done + i] += s;
          position_ += static_cast<float>(kClipRate) / kSampleRate;
        } else {
          pcm_ = nullptr;
        }
      }
    }
    if (closing_ && t_ + n > endBellAt_ && !closing_->done()) {
      // Starts within this block at its own offset.
      const size_t skip = t_ >= endBellAt_ ? 0 : endBellAt_ - t_;
      closing_->render(bowlL, bowlR, n - skip);
      for (size_t i = skip; i < n; ++i) {
        left[done + i] += bowlL[i - skip];
        right[done + i] += bowlR[i - skip];
      }
    }
    t_ += static_cast<uint32_t>(n);
    done += n;
  }
}

}  // namespace drehklang::selfcare
