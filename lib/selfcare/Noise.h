#pragma once

// Ported from Hüpattl! Kanso (github.com/bjblazko/kanso, Apache-2.0,
// Copyright 2026 The Hüpattl! Kanso Authors), web/static/js/soundscape.js (noise):
// rewritten in C++ for the device; see THIRD-PARTY.md.

// The noise layer of Sounds -- kanso's soundscape.js noise(): white, pink
// (Paul Kellet's economy filter), brown, and waves (brown noise swelling
// and ebbing every twelve seconds). Left and right are independent.

#include <cstddef>
#include <cstdint>

#include "Dsp.h"

namespace drehklang::selfcare {

// Stored in NVS: append only.
enum class NoiseKind : uint8_t { White, Pink, Brown, Waves };

class NoiseLayer {
 public:
  NoiseLayer(NoiseKind kind, uint32_t seed) : kind_(kind), random_(seed), swell_(1.0f / 12, 0.75f) {}

  NoiseKind kind() const { return kind_; }

  void render(float *left, float *right, size_t frames) {
    for (size_t i = 0; i < frames; ++i) {
      float gain = 1;
      if (kind_ == NoiseKind::Waves) gain = 0.55f + 0.45f * swell_.next();
      left[i] = sample(state_[0]) * gain;
      right[i] = sample(state_[1]) * gain;
    }
  }

 private:
  struct Channel {
    float b0 = 0, b1 = 0, b2 = 0, last = 0;
  };

  float sample(Channel &c) {
    const float white = random_.bipolar();
    switch (kind_) {
      case NoiseKind::White:
        return white * 0.3f;
      case NoiseKind::Pink:
        c.b0 = 0.99765f * c.b0 + white * 0.099046f;
        c.b1 = 0.963f * c.b1 + white * 0.2965164f;
        c.b2 = 0.57f * c.b2 + white * 1.0526913f;
        return (c.b0 + c.b1 + c.b2 + white * 0.1848f) * 0.11f;
      case NoiseKind::Brown:
      case NoiseKind::Waves:
        c.last = (c.last + 0.02f * white) / 1.02f;
        return c.last * 3.5f;
    }
    return 0;
  }

  NoiseKind kind_;
  Random random_;
  Lfo swell_;
  Channel state_[2];
};

}  // namespace drehklang::selfcare
