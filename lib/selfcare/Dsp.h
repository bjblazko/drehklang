#pragma once

// The self care engine's building blocks (docs/superpowers/specs/
// 2026-12-04-self-care-design.md): what WebAudio gave kanso's sounds --
// random numbers, a sine, biquad filters, slow oscillators -- for a
// renderer that runs on the tone output's task. Host-tested; no Arduino.

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace drehklang::selfcare {

constexpr uint32_t kSampleRate = 32000;
constexpr float kTwoPi = 6.28318530718f;

// xorshift32: seedable, so the tests hear the same sound twice.
class Random {
 public:
  explicit Random(uint32_t seed) : state_(seed ? seed : 0x9E3779B9u) {}
  uint32_t next() {
    state_ ^= state_ << 13;
    state_ ^= state_ >> 17;
    state_ ^= state_ << 5;
    return state_;
  }
  float uniform() { return static_cast<float>(next() >> 8) * (1.0f / 16777216.0f); }  // [0, 1)
  float bipolar() { return uniform() * 2.0f - 1.0f; }                                // [-1, 1)
  float between(float lo, float hi) { return lo + (hi - lo) * uniform(); }

 private:
  uint32_t state_;
};

// sin(2π phase) for phase in turns, from a table with linear interpolation.
inline float sine(float phase) {
  static constexpr size_t kSize = 1024;
  static const std::array<float, kSize + 1> table = [] {
    std::array<float, kSize + 1> t{};
    for (size_t i = 0; i <= kSize; ++i) t[i] = std::sin(kTwoPi * static_cast<float>(i) / kSize);
    return t;
  }();
  phase -= std::floor(phase);
  const float at = phase * kSize;
  const size_t i = static_cast<size_t>(at);
  const float frac = at - static_cast<float>(i);
  return table[i] + (table[i + 1] - table[i]) * frac;
}

// RBJ cookbook biquads at kSampleRate.
class Biquad {
 public:
  enum class Type { Lowpass, Highpass, Bandpass };

  void set(Type type, float hz, float q = 0.7071f) {
    const float w = kTwoPi * hz / kSampleRate;
    const float cw = std::cos(w), alpha = std::sin(w) / (2 * q);
    const float a0 = 1 + alpha;
    switch (type) {
      case Type::Lowpass:
        b0_ = (1 - cw) / 2; b1_ = 1 - cw; b2_ = b0_;
        break;
      case Type::Highpass:
        b0_ = (1 + cw) / 2; b1_ = -(1 + cw); b2_ = b0_;
        break;
      case Type::Bandpass:  // constant 0 dB peak gain
        b0_ = alpha; b1_ = 0; b2_ = -alpha;
        break;
    }
    a1_ = -2 * cw;
    a2_ = 1 - alpha;
    b0_ /= a0; b1_ /= a0; b2_ /= a0; a1_ /= a0; a2_ /= a0;
  }

  float process(float x) {
    const float y = b0_ * x + b1_ * x1_ + b2_ * x2_ - a1_ * y1_ - a2_ * y2_;
    x2_ = x1_; x1_ = x; y2_ = y1_; y1_ = y;
    return y;
  }

 private:
  float b0_ = 1, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0;
  float x1_ = 0, x2_ = 0, y1_ = 0, y2_ = 0;
};

// A slow sine oscillator: per sample (next) or per chunk (advance).
class Lfo {
 public:
  Lfo() = default;
  Lfo(float hz, float phaseTurns) : step_(hz / kSampleRate), phase_(phaseTurns) {}
  float next() {
    const float v = sine(phase_);
    phase_ += step_;
    if (phase_ >= 1) phase_ -= 1;
    return v;
  }
  float advance(size_t frames) {
    const float v = sine(phase_);
    phase_ += step_ * static_cast<float>(frames);
    phase_ -= std::floor(phase_);
    return v;
  }

 private:
  float step_ = 0;
  float phase_ = 0;
};

// Something that happens now and then: first after `first` seconds, then
// every `min`-`max` seconds at random (the chord's chimes). tick() once a
// sample; true when it is due.
class RandomInterval {
 public:
  RandomInterval(float first, float min, float max)
      : left_(static_cast<uint32_t>(first * kSampleRate)), min_(min), max_(max) {}
  bool tick(Random &random) {
    if (left_-- > 0) return false;
    left_ = static_cast<uint32_t>(random.between(min_, max_) * kSampleRate) - 1;
    return true;
  }

 private:
  uint32_t left_;
  float min_, max_;
};

}  // namespace drehklang::selfcare
