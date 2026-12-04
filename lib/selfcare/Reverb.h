#pragma once

// A room for the soundscapes. kanso convolves with seconds of decaying
// noise (soundscape.js reverb()); too costly on the device, so this is
// Freeverb's network -- eight combs and four allpasses per side -- with
// the comb feedback set so the tail falls 60 dB in `seconds`, and the
// input scaled so an impulse comes out with about unit energy, as
// WebAudio's normalised convolver does.

#include <cmath>
#include <vector>

#include "Dsp.h"

namespace drehklang::selfcare {

class Reverb {
 public:
  explicit Reverb(float seconds) {
    static const int kCombs[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
    static const int kAllpasses[4] = {556, 441, 341, 225};
    float meanG2 = 0;
    for (int side = 0; side < 2; ++side) {
      for (int i = 0; i < 8; ++i) {
        const int length = scaled(kCombs[i] + side * kSpread);
        const float g = std::pow(10.0f, -3.0f * length / (seconds * kSampleRate));
        combs_[side][i].init(length, g);
        meanG2 += g * g / 16;
      }
      for (int i = 0; i < 4; ++i) allpasses_[side][i].init(scaled(kAllpasses[i] + side * kSpread));
    }
    inputGain_ = std::sqrt((1 - meanG2) / 8);
  }

  void process(float in, float &left, float &right) {
    const float x = in * inputGain_;
    float out[2];
    for (int side = 0; side < 2; ++side) {
      float acc = 0;
      for (auto &comb : combs_[side]) acc += comb.process(x);
      for (auto &allpass : allpasses_[side]) acc = allpass.process(acc);
      out[side] = acc;
    }
    left = out[0];
    right = out[1];
  }

 private:
  static constexpr int kSpread = 23;
  static constexpr float kDamping = 0.2f;
  static int scaled(int samplesAt44k) { return samplesAt44k * static_cast<int>(kSampleRate) / 44100; }

  struct Comb {
    std::vector<float> line;
    size_t at = 0;
    float feedback = 0, store = 0;
    void init(int length, float g) {
      line.assign(static_cast<size_t>(length), 0.f);
      feedback = g;
    }
    float process(float in) {
      const float out = line[at];
      store = out * (1 - kDamping) + store * kDamping;
      line[at] = in + store * feedback;
      if (++at == line.size()) at = 0;
      return out;
    }
  };
  struct Allpass {
    std::vector<float> line;
    size_t at = 0;
    void init(int length) { line.assign(static_cast<size_t>(length), 0.f); }
    float process(float in) {
      const float buffered = line[at];
      line[at] = in + buffered * 0.5f;
      if (++at == line.size()) at = 0;
      return buffered - in;
    }
  };

  Comb combs_[2][8];
  Allpass allpasses_[2][4];
  float inputGain_ = 1;
};

}  // namespace drehklang::selfcare
