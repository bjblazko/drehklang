#pragma once
// SPIKE (throwaway): kanso's pink noise and "chord with chimes"
// (web/static/js/soundscape.js) on the device, to hear and to measure.
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace drehklang::signal {

class SpikeSoundscape {
 public:
  static constexpr uint32_t kRate = 32000;
  float noiseLevel = 0.5f, padLevel = 0.5f, master = 1.0f;

  SpikeSoundscape() {
    // Freeverb tunings (44.1 kHz), scaled to kRate.
    static const int combs[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
    static const int aps[4] = {556, 441, 341, 225};
    for (int ch = 0; ch < 2; ++ch) {
      for (int i = 0; i < 8; ++i) comb_[ch][i].init(scale(combs[i] + ch * 23));
      for (int i = 0; i < 4; ++i) ap_[ch][i].init(scale(aps[i] + ch * 23));
    }
    for (int v = 0; v < 5; ++v) {
      detune_[v] = std::pow(2.0f, ((rnd() - 0.5f) * 8) / 1200.0f);
      lfoRate_[v] = 0.03f + rnd() * 0.05f;
      lfoPhase_[v] = rnd();
    }
    nextChime_ = 4.0f;
  }

  // Interleaved stereo, `frames` frames.
  void render(int16_t *out, size_t frames) {
    static const float chord[5] = {110.f, 164.81f, 220.f, 246.94f, 329.63f};
    static const float chimes[5] = {440.f, 523.25f, 587.33f, 659.25f, 783.99f};
    const float dt = 1.0f / kRate;
    // Per-chunk LFO values (they move over tens of seconds).
    float amp[5];
    for (int v = 0; v < 5; ++v) {
      lfoPhase_[v] += lfoRate_[v] * dt * frames;
      if (lfoPhase_[v] > 1) lfoPhase_[v] -= 1;
      amp[v] = 0.05f + 0.04f * std::sin(6.2831853f * lfoPhase_[v]);
    }
    for (size_t i = 0; i < frames; ++i) {
      t_ += dt;
      // Chord: five sines, lowpass 900 Hz.
      float c = 0;
      for (int v = 0; v < 5; ++v) {
        phase_[v] += chord[v] * detune_[v] * dt;
        if (phase_[v] >= 1) phase_[v] -= 1;
        c += amp[v] * sinApprox(phase_[v]);
      }
      c = lp_.process(c);
      // Chime: one at a time, 6 s decay, into the room only.
      if (t_ >= nextChime_) {
        chimeFreq_ = chimes[std::rand() % 5];
        chimeStart_ = t_;
        chimePhase_ = 0;
        nextChime_ = t_ + 7.0f + rnd() * 9.0f;
      }
      float chime = 0;
      const float age = t_ - chimeStart_;
      if (chimeStart_ >= 0 && age < 6.0f) {
        chimePhase_ += chimeFreq_ * dt;
        if (chimePhase_ >= 1) chimePhase_ -= 1;
        const float env = age < 0.05f ? 0.06f * age / 0.05f : 0.06f * std::exp(-(age - 0.05f) * 1.5f);
        chime = env * sinApprox(chimePhase_);
      }
      const float roomIn = (c + chime) * 0.25f;
      float wet[2];
      for (int ch = 0; ch < 2; ++ch) {
        float acc = 0;
        for (int k = 0; k < 8; ++k) acc += comb_[ch][k].process(roomIn);
        for (int k = 0; k < 4; ++k) acc = ap_[ch][k].process(acc);
        wet[ch] = acc;
      }
      for (int ch = 0; ch < 2; ++ch) {
        const float pink = pink_[ch].next() * noiseLevel;
        const float pad = (c + wet[ch]) * padLevel;
        float s = (pink + pad) * master;
        if (s > 1) s = 1;
        if (s < -1) s = -1;
        out[i * 2 + ch] = static_cast<int16_t>(s * 32000);
      }
    }
  }

 private:
  static float rnd() { return static_cast<float>(std::rand()) / RAND_MAX; }
  static int scale(int n) { return n * static_cast<int>(kRate) / 44100; }
  static float sinApprox(float p) { return std::sin(6.2831853f * p); }

  struct Comb {
    std::vector<float> buf; size_t i = 0; float store = 0;
    void init(int n) { buf.assign(n, 0.f); }
    float process(float in) {
      float out = buf[i];
      store = out * 0.8f + store * 0.2f;  // damping
      buf[i] = in + store * 0.88f;        // feedback: ~4 s room
      if (++i >= buf.size()) i = 0;
      return out;
    }
  };
  struct Allpass {
    std::vector<float> buf; size_t i = 0;
    void init(int n) { buf.assign(n, 0.f); }
    float process(float in) {
      float b = buf[i];
      float out = -in + b;
      buf[i] = in + b * 0.5f;
      if (++i >= buf.size()) i = 0;
      return out;
    }
  };
  struct Pink {  // Paul Kellet's economy filter, as in kanso.
    float b0 = 0, b1 = 0, b2 = 0;
    float next() {
      const float w = rnd() * 2 - 1;
      b0 = 0.99765f * b0 + w * 0.099046f;
      b1 = 0.963f * b1 + w * 0.2965164f;
      b2 = 0.57f * b2 + w * 1.0526913f;
      return (b0 + b1 + b2 + w * 0.1848f) * 0.11f;
    }
  };
  struct Lowpass {  // RBJ biquad, 900 Hz, Q 0.707 at 32 kHz.
    float b0, b1, b2, a1, a2, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    Lowpass() {
      const float w = 6.2831853f * 900.f / kRate, cw = std::cos(w), al = std::sin(w) / (2 * 0.7071f);
      const float a0 = 1 + al;
      b0 = (1 - cw) / 2 / a0; b1 = (1 - cw) / a0; b2 = b0; a1 = -2 * cw / a0; a2 = (1 - al) / a0;
    }
    float process(float x) {
      const float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
      x2 = x1; x1 = x; y2 = y1; y1 = y;
      return y;
    }
  };

  Comb comb_[2][8];
  Allpass ap_[2][4];
  Pink pink_[2];
  Lowpass lp_;
  float phase_[5] = {}, detune_[5], lfoRate_[5], lfoPhase_[5];
  float t_ = 0, nextChime_ = 0, chimeStart_ = -1, chimeFreq_ = 0, chimePhase_ = 0;
};

}  // namespace drehklang::signal
