#pragma once

// Ported from Hüpattl! Kanso (github.com/bjblazko/kanso, Apache-2.0,
// Copyright 2026 The Hüpattl! Kanso Authors), web/static/js/gong.js (bowl):
// rewritten in C++ for the device; see THIRD-PARTY.md.

// The deep singing bowl that opens and closes a meditation -- kanso's
// gong.js bowl(): partials over G2 (98 Hz), each two tones a little apart
// so they beat slowly; a soft strike, a long natural decay and a gentle
// fade over each tone's last 1.5 s; a hum an octave below swelling in;
// all in a 6 s room. Everything it needs is made in the constructor, so
// rendering never allocates.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "Dsp.h"
#include "Reverb.h"

namespace drehklang::selfcare {

class Bowl {
 public:
  static constexpr float kRoomSeconds = 6;

  Bowl(float lengthSeconds, float level) : length_(lengthSeconds), level_(level), room_(kRoomSeconds) {
    // [ratio, peak, share of the length, beat in Hz]
    static const float kPartials[4][4] = {{1, 0.2f, 1, 0.6f}, {2.71f, 0.07f, 0.6f, 1.1f}, {5.15f, 0.025f, 0.35f, 1.7f},
                                          {8.17f, 0.01f, 0.2f, 2.3f}};
    for (int p = 0; p < 4; ++p) {
      for (int t = 0; t < 2; ++t) {
        Tone &tone = tones_[p * 2 + t];
        tone.freq = kBase * kPartials[p][0] + (t ? kPartials[p][3] : 0);
        tone.peak = kPartials[p][1];
        tone.length = lengthSeconds * kPartials[p][2];
        tone.decay = std::exp(-1.0f / (tone.length * 0.5f * kSampleRate));
        tone.rise = std::pow(tone.peak / kSilent, 1.0f / (kStrike * kSampleRate));
      }
    }
    humDecay_ = std::exp(-1.0f / (lengthSeconds * 0.3f * kSampleRate));
    humRise_ = std::pow(0.12f / kSilent, 1.0f / (1.5f * kSampleRate));
    end_ = static_cast<uint32_t>((lengthSeconds + kRoomSeconds) * kSampleRate);
  }

  bool done() const { return t_ >= end_; }

  void render(float *left, float *right, size_t frames) {
    for (size_t i = 0; i < frames; ++i, ++t_) {
      const float seconds = static_cast<float>(t_) / kSampleRate;
      float bus = 0;
      for (auto &tone : tones_) bus += tone.next(seconds);
      bus += hum(seconds);
      bus *= level_;
      float wetL, wetR;
      room_.process(bus, wetL, wetR);
      left[i] = bus + 0.5f * wetL;
      right[i] = bus + 0.5f * wetR;
    }
  }

 private:
  static constexpr float kBase = 98;           // G2
  static constexpr float kStrike = 0.09f;      // a soft mallet, no click
  static constexpr float kSilent = 0.0001f;

  struct Tone {
    // rise: the strike's exponential ramp as a factor per sample -- a pow()
    // per sample cost 7 ms of a 4 ms chunk on the device.
    float freq = 0, peak = 0, length = 0, decay = 1, rise = 1, phase = 0, amp = kSilent;
    float next(float t) {
      if (t >= length) return 0;
      const float s = sine(phase) * amp;
      phase += freq / kSampleRate;
      if (phase >= 1) phase -= 1;
      if (t < kStrike) {
        amp *= rise;
      } else {
        amp *= decay;
      }
      const float fadeFrom = std::max(0.1f, length - 1.5f);
      return t < fadeFrom ? s : s * (length - t) / (length - fadeFrom);
    }
  };

  // The octave below: swells in over 1.5 s, then dies away.
  float hum(float t) {
    if (t >= length_) return 0;
    const float s = sine(humPhase_) * humAmp_;
    humPhase_ += kBase / 2 / kSampleRate;
    if (humPhase_ >= 1) humPhase_ -= 1;
    if (t < 1.5f) {
      humAmp_ *= humRise_;
    } else {
      humAmp_ *= humDecay_;
    }
    return s;
  }

  float length_, level_;
  Reverb room_;
  Tone tones_[8];
  float humPhase_ = 0, humAmp_ = kSilent, humDecay_ = 1, humRise_ = 1;
  uint32_t t_ = 0, end_ = 0;
};

}  // namespace drehklang::selfcare
