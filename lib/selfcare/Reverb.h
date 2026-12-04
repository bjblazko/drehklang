#pragma once

// A room for the soundscapes. kanso convolves with seconds of decaying
// noise (soundscape.js reverb()); too costly on the device, so this is
// Freeverb's network -- eight combs and four (true) allpasses per side -- with
// the comb feedback set so the tail falls 60 dB in `seconds`. Its level
// follows WebAudio's normalised convolver, which scales any impulse
// response to an energy of about 0.066 x its length in seconds (Chromium:
// 1/rms x 0.00125 calibration, at 44.1-48 kHz) -- so a 7 s room is louder
// than a 4 s one there, and here.

#include <algorithm>
#include <cmath>
#include <vector>

#include "Dsp.h"

namespace drehklang::selfcare {

class Reverb {
 public:
  explicit Reverb(float seconds) {
    static const int kCombs[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
    static const int kAllpasses[4] = {556, 441, 341, 225};
    for (int side = 0; side < 2; ++side) {
      for (int i = 0; i < 8; ++i) {
        const int length = scaled(kCombs[i] + side * kSpread);
        const float g = std::pow(10.0f, -3.0f * length / (seconds * kSampleRate));
        combs_[side][i].init(length, g);
      }
      for (int i = 0; i < 4; ++i) allpasses_[side][i].init(scaled(kAllpasses[i] + side * kSpread));
    }
    // Measured, not derived: the damped combs and Freeverb's (not quite
    // allpass) allpasses defy a closed form. One impulse through the
    // network, then the lines are cleared again.
    float energy = 0;
    const size_t tail = static_cast<size_t>(seconds * kSampleRate);
    for (size_t i = 0; i < tail; ++i) {
      float l, r;
      process(i == 0 ? 1.f : 0.f, l, r);
      energy += l * l;
    }
    clear();
    inputGain_ = std::sqrt(0.066f * seconds / energy);
  }

  void clear() {
    for (auto &side : combs_)
      for (auto &comb : side) comb.reset();
    for (auto &side : allpasses_)
      for (auto &allpass : side) allpass.reset();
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
  static constexpr float kDamping = 0.0f;  // kanso's room decays evenly at every frequency
  static int scaled(int samplesAt44k) { return samplesAt44k * static_cast<int>(kSampleRate) / 44100; }

  struct Comb {
    std::vector<float> line;
    size_t at = 0;
    float feedback = 0, store = 0;
    void init(int length, float g) {
      line.assign(static_cast<size_t>(length), 0.f);
      feedback = g;
    }
    void reset() {
      std::fill(line.begin(), line.end(), 0.f);
      at = 0;
      store = 0;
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
    void reset() {
      std::fill(line.begin(), line.end(), 0.f);
      at = 0;
    }
    // A true Schroeder allpass (Freeverb's own is not flat: it took 5-8 dB
    // off the music box's high notes against kanso's room).
    float process(float in) {
      const float buffered = line[at];
      const float v = in + 0.5f * buffered;
      line[at] = v;
      if (++at == line.size()) at = 0;
      return buffered - 0.5f * v;
    }
  };

  Comb combs_[2][8];
  Allpass allpasses_[2][4];
  float inputGain_ = 1;  // 1 while the constructor measures
};

}  // namespace drehklang::selfcare
