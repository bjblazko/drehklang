// Audio rendering: optimised for speed, not size (the firmware builds
// with -Os; measured on the device, docs/adr/0036).
#pragma GCC optimize("O2")

#include "Session.h"

#include <algorithm>

namespace drehklang::selfcare {

namespace {
constexpr size_t kBlock = 128;
// sounds.js: the soundscape's slider feeds a gain of 1.6 x its value.
constexpr float kScapeGain = 1.6f;
}  // namespace

void Session::prepareSounds(const SoundsChoice &choice) {
  choice_ = choice;
  noise_ = std::make_unique<NoiseLayer>(choice.noise, seed_ * 2 + 1);
  scape_ = Soundscape::make(choice.scape, seed_ * 2 + 2);
  noiseLevel_ = choice.noiseLevel;
  scapeLevel_ = choice.scapeLevel;
  a_.assign(kBlock, 0);
  b_.assign(kBlock, 0);
  c_.assign(kBlock, 0);
  d_.assign(kBlock, 0);
}

void Session::startMeditation(std::unique_ptr<MeditationPlayer> player, std::optional<SoundsChoice> after) {
  meditation_ = std::move(player);
  soundsFollow_ = after.has_value();
  if (soundsFollow_) prepareSounds(*after);
  a_.assign(kBlock, 0);
  b_.assign(kBlock, 0);
  phase_ = Phase::Meditation;
}

void Session::startSounds(const SoundsChoice &choice) {
  meditation_.reset();
  prepareSounds(choice);
  beginSounds(false);
}

void Session::beginSounds(bool fadeIn) {
  soundsT_ = 0;
  fadeIn_ = fadeIn;
  phase_ = Phase::Sounds;
}

void Session::setLevels(float noise, float scape) {
  choice_.noiseLevel = std::clamp(noise, 0.0f, 1.0f);
  choice_.scapeLevel = std::clamp(scape, 0.0f, 1.0f);
}

void Session::stop() {
  if (phase_ == Phase::Idle || phase_ == Phase::Ending) return;
  stopFrom_ = phase_ == Phase::Sounds ? soundsGain() : 1;
  stopLeft_ = static_cast<uint32_t>(kStopSeconds * kSampleRate);
  phase_ = Phase::Ending;
}

float Session::remainingSeconds() const {
  switch (phase_) {
    case Phase::Meditation: return meditation_->total() - meditation_->elapsed();
    case Phase::Sounds:
      if (choice_.timerMinutes == 0) return -1;
      return std::max(0.0f, choice_.timerMinutes * 60.0f - static_cast<float>(soundsT_) / kSampleRate);
    default: return 0;
  }
}

// The fade-in after a meditation and the timer's fade-out, as one gain.
float Session::soundsGain() const {
  const float t = static_cast<float>(soundsT_) / kSampleRate;
  float gain = 1;
  if (fadeIn_ && t < kFadeInSeconds) gain = t / kFadeInSeconds;
  if (choice_.timerMinutes > 0) {
    const float left = choice_.timerMinutes * 60.0f - t;
    if (left < kTimerFadeSeconds) gain *= std::max(0.0f, left / kTimerFadeSeconds);
  }
  return gain;
}

void Session::render(int16_t *interleaved, size_t frames) {
  for (size_t done = 0; done < frames;) {
    const size_t n = std::min(kBlock, frames - done);
    int16_t *out = interleaved + done * 2;
    std::fill(a_.begin(), a_.end(), 0.0f);
    std::fill(b_.begin(), b_.end(), 0.0f);
    float *left = a_.data(), *right = b_.data();
    bool sounds = phase_ == Phase::Sounds || (phase_ == Phase::Ending && !meditation_);

    if (phase_ == Phase::Meditation || (phase_ == Phase::Ending && meditation_)) {
      meditation_->render(left, right, n);
      if (phase_ == Phase::Meditation && meditation_->done()) {
        meditation_.reset();
        if (soundsFollow_) {
          beginSounds(true);
        } else {
          phase_ = Phase::Idle;
        }
      }
    } else if (sounds && noise_) {
      noise_->render(c_.data(), d_.data(), n);
      // Levels ramp across the block, so a change never clicks.
      const float n0 = noiseLevel_, n1 = choice_.noiseLevel;
      const float s0 = scapeLevel_, s1 = choice_.scapeLevel;
      for (size_t i = 0; i < n; ++i) {
        const float k = static_cast<float>(i + 1) / n;
        const float g = n0 + (n1 - n0) * k;
        left[i] = c_[i] * g;
        right[i] = d_[i] * g;
      }
      scape_->render(c_.data(), d_.data(), n);
      for (size_t i = 0; i < n; ++i) {
        const float k = static_cast<float>(i + 1) / n;
        const float g = (s0 + (s1 - s0) * k) * kScapeGain;
        left[i] += c_[i] * g;
        right[i] += d_[i] * g;
      }
      noiseLevel_ = n1;
      scapeLevel_ = s1;
      if (phase_ == Phase::Sounds) {
        const float g0 = soundsGain();
        soundsT_ += n;
        const float g1 = soundsGain();
        for (size_t i = 0; i < n; ++i) {
          const float g = g0 + (g1 - g0) * static_cast<float>(i + 1) / n;
          left[i] *= g;
          right[i] *= g;
        }
        if (choice_.timerMinutes > 0 && remainingSeconds() <= 0) phase_ = Phase::Idle;
      }
    }

    if (phase_ == Phase::Ending) {
      const uint32_t total = static_cast<uint32_t>(kStopSeconds * kSampleRate);
      for (size_t i = 0; i < n; ++i) {
        const float g = stopLeft_ > 0 ? stopFrom_ * static_cast<float>(stopLeft_) / total : 0;
        left[i] *= g;
        right[i] *= g;
        if (stopLeft_ > 0) --stopLeft_;
      }
      if (stopLeft_ == 0) {
        phase_ = Phase::Idle;
        meditation_.reset();
      }
    }

    for (size_t i = 0; i < n; ++i) {
      out[i * 2] = static_cast<int16_t>(std::clamp(left[i], -1.0f, 1.0f) * 32767);
      out[i * 2 + 1] = static_cast<int16_t>(std::clamp(right[i], -1.0f, 1.0f) * 32767);
    }
    if (phase_ == Phase::Idle) {
      // Everything after the end of this block is silence.
      std::fill(interleaved + (done + n) * 2, interleaved + frames * 2, int16_t{0});
      return;
    }
    done += n;
  }
}

}  // namespace drehklang::selfcare
