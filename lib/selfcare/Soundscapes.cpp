// Audio rendering: optimised for speed, not size (the firmware builds
// with -Os; measured on the device, docs/adr/0036).
#pragma GCC optimize("O2")

#include "Soundscapes.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "Dsp.h"
#include "Reverb.h"

namespace drehklang::selfcare {

namespace {

// WebAudio reads a lowpass/highpass Q in dB; its default, 1 dB, is this.
constexpr float kWebAudioQ = 1.122f;
constexpr float kSilent = 0.0001f;  // where kanso's exponential ramps start and end

float seconds(float s) { return s * kSampleRate; }
float cents(float c) { return std::pow(2.0f, c / 1200.0f); }

// Key: lofi's electric piano, a sine plus a triangle at a quarter of its
// level -- kanso plays them as two notes with one pitch and one envelope.
enum class Wave : uint8_t { Sine, Triangle, Saw, Noise, Key };

// A note as kanso schedules it: starts after a delay, rises exponentially
// from silence to `level` in `attack`, falls exponentially back to silence
// at `length`; optionally a frequency sweep (the kick) and a filter (the
// hi-hats and snare).
struct Note {
  bool active = false;
  Wave wave = Wave::Sine;
  int bus = 0;
  bool tape = false;  // follows the lofi keys' shared wobble
  uint32_t delay = 0, attackLeft = 0, decayLeft = 0, sweepLeft = 0;
  float phase = 0, freq = 0, sweep = 1, amp = kSilent, attackMul = 1, decayMul = 1;
  bool filtered = false;
  Biquad filter;
};

void start(Note &n, Wave wave, float freq, float delaySeconds, float level, float attack, float length, int bus = 0) {
  n = Note{};
  n.active = true;
  n.wave = wave;
  n.freq = freq;
  n.bus = bus;
  n.delay = static_cast<uint32_t>(seconds(delaySeconds));
  n.attackLeft = std::max<uint32_t>(1, static_cast<uint32_t>(seconds(attack)));
  n.decayLeft = std::max<uint32_t>(1, static_cast<uint32_t>(seconds(length - attack)));
  n.attackMul = std::pow(level / kSilent, 1.0f / n.attackLeft);
  n.decayMul = std::pow(kSilent / level, 1.0f / n.decayLeft);
}

// PolyBLEP: takes the alias out of a saw's jump.
float polyBlep(float t, float dt) {
  if (t < dt) {
    t /= dt;
    return t + t - t * t - 1;
  }
  if (t > 1 - dt) {
    t = (t - 1) / dt;
    return t * t + t + t + 1;
  }
  return 0;
}

float wave(Wave w, float phase, float dt, Random &random) {
  switch (w) {
    case Wave::Sine: return sine(phase);
    case Wave::Triangle: return 4 * std::fabs(phase - 0.5f) - 1;
    case Wave::Saw: return 2 * phase - 1 - polyBlep(phase, dt);
    case Wave::Noise: return random.bipolar();
    case Wave::Key: return sine(phase) + 0.25f * (4 * std::fabs(phase - 0.5f) - 1);
  }
  return 0;
}

// The next sample of a note, or 0 while it waits; frees it at its end.
float play(Note &n, Random &random, float detune = 1) {
  if (!n.active) return 0;
  if (n.delay > 0) {
    --n.delay;
    return 0;
  }
  const float dt = n.freq * detune * (1.0f / kSampleRate);
  float s = wave(n.wave, n.phase, dt, random);
  n.phase += dt;
  if (n.phase >= 1) n.phase -= 1;
  if (n.sweepLeft > 0) {
    n.freq *= n.sweep;
    --n.sweepLeft;
  }
  if (n.filtered) s = n.filter.process(s);
  s *= n.amp;
  if (n.attackLeft > 0) {
    n.amp *= n.attackMul;
    --n.attackLeft;
  } else if (n.decayLeft > 0) {
    n.amp *= n.decayMul;
    --n.decayLeft;
  } else {
    n.active = false;
  }
  return s;
}

// Notes and the list of the sounding ones, so a sample costs only what
// sounds (Lofi keeps ~50 of 96 slots busy; scanning all of them every
// sample was most of its time on the device).
template <size_t N>
class NotePool {
 public:
  Note &add() {
    for (size_t i = 0; i < N; ++i) {
      if (!notes_[i].active && !listed_[i]) {
        listed_[i] = true;
        live_[count_++] = static_cast<uint8_t>(i);
        return notes_[i];
      }
    }
    return notes_[live_[0]];  // Full (never seen with these sizes): the first gives way.
  }

  // Calls each(note) for every listed note; drops the ones that ended.
  template <typename Each>
  void forEach(Each each) {
    for (size_t i = 0; i < count_;) {
      Note &n = notes_[live_[i]];
      each(n);
      if (!n.active) {
        listed_[live_[i]] = false;
        live_[i] = live_[--count_];
      } else {
        ++i;
      }
    }
  }

 private:
  std::array<Note, N> notes_;
  std::array<uint8_t, N> live_{};
  std::array<bool, N> listed_{};
  size_t count_ = 0;
};

// A tone that runs until stopped, with a slowly moving gain.
struct Drone {
  Wave wave = Wave::Sine;
  float phase = 0, freq = 0, level = 0, detune = 1;
};

// --- The chord with chimes (soundscape.js drone) ---

class Chord : public Soundscape {
 public:
  explicit Chord(uint32_t seed) : random_(seed), room_(4), chimeClock_(4, 7, 16) {
    static const float kChord[5] = {110, 164.81f, 220, 246.94f, 329.63f};
    for (int v = 0; v < 5; ++v) {
      voices_[v].freq = kChord[v];
      voices_[v].detune = cents((random_.uniform() - 0.5f) * 8);
      lfo_[v] = Lfo(0.03f + random_.uniform() * 0.05f, 0);
    }
    tone_.set(Biquad::Type::Lowpass, 900, kWebAudioQ);
  }

  void render(float *left, float *right, size_t frames) override {
    static const float kChimes[5] = {440, 523.25f, 587.33f, 659.25f, 783.99f};
    float gain[5];
    for (int v = 0; v < 5; ++v) gain[v] = 0.05f + 0.04f * lfo_[v].advance(frames);
    for (size_t i = 0; i < frames; ++i) {
      if (chimeClock_.tick(random_)) {
        start(chimes_.add(), Wave::Sine, kChimes[random_.next() % 5], 0, 0.06f, 0.05f, 6);
      }
      float chord = 0;
      for (int v = 0; v < 5; ++v) {
        Drone &d = voices_[v];
        chord += gain[v] * sine(d.phase);
        d.phase += d.freq * d.detune / kSampleRate;
        if (d.phase >= 1) d.phase -= 1;
      }
      chord = tone_.process(chord);
      float chime = 0;
      chimes_.forEach([&](Note &n) { chime += play(n, random_); });
      float wetL, wetR;
      room_.process(chord + chime, wetL, wetR);
      left[i] = chord + wetL;
      right[i] = chord + wetR;
    }
  }

 private:
  Random random_;
  Reverb room_;
  Biquad tone_;
  Drone voices_[5];
  Lfo lfo_[5];
  NotePool<2> chimes_;
  RandomInterval chimeClock_;
};

// --- A deep drone (pads.js deep) ---

class Deep : public Soundscape {
 public:
  explicit Deep(uint32_t) : cutoff_(1.0f / 60, 0), q_(1.0f / 23, 0) {
    const struct { float f; Wave w; float level; } kVoices[4] = {
        {55, Wave::Saw, 0.06f}, {55.4f, Wave::Saw, 0.06f}, {82.41f, Wave::Triangle, 0.08f}, {110, Wave::Sine, 0.08f}};
    for (int v = 0; v < 4; ++v) voices_[v] = Drone{kVoices[v].w, 0, kVoices[v].f, kVoices[v].level, 1};
  }

  void render(float *left, float *right, size_t frames) override {
    // Q 1 dB ± 0.03, as WebAudio reads it.
    const float qDb = 1 + 0.03f * q_.advance(frames);
    filter_.set(Biquad::Type::Lowpass, 320 + 160 * cutoff_.advance(frames), std::pow(10.0f, qDb / 20));
    for (size_t i = 0; i < frames; ++i) {
      float s = 0;
      for (auto &d : voices_) {
        const float dt = d.freq / kSampleRate;
        s += d.level * wave(d.wave, d.phase, dt, unused_);
        d.phase += dt;
        if (d.phase >= 1) d.phase -= 1;
      }
      left[i] = right[i] = filter_.process(s) * kTrim;
    }
  }

 private:
  static constexpr float kTrim = 1.2f;
  Drone voices_[4];
  Lfo cutoff_, q_;
  Biquad filter_;
  Random unused_{1};
};

// --- Spheres (pads.js spheres) ---

class Spheres : public Soundscape {
 public:
  explicit Spheres(uint32_t seed) : random_(seed), room_(7) {
    static const float kSphere[6] = {146.83f, 220, 329.63f, 415.3f, 554.37f, 659.25f};
    for (int v = 0; v < 6; ++v) {
      voices_[v] = Drone{Wave::Triangle, 0, kSphere[v], 0.025f, 1};
      swell_[v] = Lfo(0.015f + random_.uniform() * 0.04f, 0);
      drift_[v] = Lfo(0.2f + random_.uniform() * 0.2f, 0);
    }
    soft_.set(Biquad::Type::Lowpass, 2400, kWebAudioQ);
  }

  void render(float *left, float *right, size_t frames) override {
    float gain[6], detune[6];
    for (int v = 0; v < 6; ++v) {
      gain[v] = 0.025f + 0.025f * swell_[v].advance(frames);
      detune[v] = cents(3 * drift_[v].advance(frames));
    }
    for (size_t i = 0; i < frames; ++i) {
      float s = 0;
      for (int v = 0; v < 6; ++v) {
        Drone &d = voices_[v];
        s += gain[v] * (4 * std::fabs(d.phase - 0.5f) - 1);
        d.phase += d.freq * detune[v] / kSampleRate;
        if (d.phase >= 1) d.phase -= 1;
      }
      s = soft_.process(s);
      float wetL, wetR;
      room_.process(s, wetL, wetR);
      left[i] = (wetL + 0.25f * s) * kTrim;
      right[i] = (wetR + 0.25f * s) * kTrim;
    }
  }

 private:
  static constexpr float kTrim = 2.8f;
  Random random_;
  Reverb room_;
  Biquad soft_;
  Drone voices_[6];
  Lfo swell_[6], drift_[6];
};

// --- A music box (pads.js musicbox) ---

class MusicBox : public Soundscape {
 public:
  explicit MusicBox(uint32_t seed) : random_(seed), room_(5) { untilNext_ = static_cast<uint32_t>(seconds(0.3f)); }

  void render(float *left, float *right, size_t frames) override {
    for (size_t i = 0; i < frames; ++i) {
      if (untilNext_-- == 0) untilNext_ = static_cast<uint32_t>(seconds(step()));
      float s = 0;
      notes_.forEach([&](Note &n) { s += play(n, random_); });
      float wetL, wetR;
      room_.process(s, wetL, wetR);
      left[i] = (wetL + 0.5f * s) * kTrim;
      right[i] = (wetR + 0.5f * s) * kTrim;
    }
  }

 private:
  static constexpr float kTrim = 3.5f;

  // One note of a phrase; returns the seconds until the next.
  float step() {
    static const float kBox[8] = {523.25f, 587.33f, 659.25f, 783.99f, 880, 1046.5f, 1174.66f, 1318.51f};
    static const int kSteps[6] = {-2, -1, -1, 1, 1, 2};
    if (left_ == 0) left_ = 3 + static_cast<int>(random_.uniform() * 4);
    note_ = std::clamp(note_ + kSteps[static_cast<int>(random_.uniform() * 6)], 0, 7);
    const float level = 0.05f + random_.uniform() * 0.03f;
    // A bright tine over a soft fundamental.
    start(notes_.add(), Wave::Sine, kBox[note_], 0, level, 0.005f, 3);
    start(notes_.add(), Wave::Sine, kBox[note_] * 4, 0, level * 0.25f, 0.005f, 0.4f);
    left_ -= 1;
    return left_ == 0 ? 4 + random_.uniform() * 5 : 0.55f + random_.uniform() * 0.35f;
  }

  Random random_;
  Reverb room_;
  NotePool<16> notes_;
  int note_ = 3, left_ = 0;
  uint32_t untilNext_;
};

// --- Lofi with bass (lofi.js) ---

class Lofi : public Soundscape {
 public:
  explicit Lofi(uint32_t seed) : random_(seed), tape_(0.5f, 0), tremolo_(4.5f, 0) {
    soft_.set(Biquad::Type::Lowpass, 1500, kWebAudioQ);
    low_.set(Biquad::Type::Lowpass, 260, kWebAudioQ);
    dull_.set(Biquad::Type::Lowpass, 3200, kWebAudioQ);
    untilBar_ = static_cast<uint32_t>(seconds(0.3f));
  }

  void render(float *left, float *right, size_t frames) override {
    const float tape = cents(7 * tape_.advance(frames));
    for (size_t i = 0; i < frames; ++i) {
      if (untilBar_-- == 0) {
        bar();
        untilBar_ = static_cast<uint32_t>(seconds(4 * kBeat)) - 1;
      }
      float bus[3] = {0, 0, 0};
      notes_.forEach([&](Note &n) { bus[n.bus] += play(n, random_, n.tape ? tape : 1); });
      const float keys = soft_.process(bus[kKeys] * (1 + 0.25f * tremolo_.next()));
      // Vinyl: a faint hiss and a sparse click (kanso: 0.0004 a sample at 48 kHz).
      float crackle = random_.bipolar() * 0.004f;
      if (random_.uniform() < 0.0006f) crackle += (random_.uniform() - 0.5f) * 0.5f;
      const float s = dull_.process(keys + low_.process(bus[kLow]) + 0.7f * bus[kDrums] + crackle) * kTrim;
      left[i] = right[i] = s;
    }
  }

 private:
  static constexpr float kTrim = 1.8f;
  static constexpr float kBeat = 60.0f / 72;
  enum Bus { kKeys = 0, kLow = 1, kDrums = 2 };

  void keys(const float *freqs, float at, float level) {
    for (int i = 0; i < 4; ++i) {
      Note &n = notes_.add();
      start(n, Wave::Key, freqs[i], at + i * 0.025f, level, 0.012f, kBeat * 3.6f, kKeys);
      n.tape = true;
    }
  }
  void bass(float freq, float at, float length) {
    start(notes_.add(), Wave::Triangle, freq, at, 0.22f, 0.012f, length, kLow);
  }
  void kick(float at, float level) {
    Note &n = notes_.add();
    start(n, Wave::Sine, 110, at, level, 0.012f, 0.35f, kDrums);
    n.sweepLeft = static_cast<uint32_t>(seconds(0.18f));
    n.sweep = std::pow(42.0f / 110, 1.0f / n.sweepLeft);
  }
  void hiss(float at, float level, float length, Biquad::Type type, float freq) {
    Note &n = notes_.add();
    start(n, Wave::Noise, 0, at, level, 0.012f, length, kDrums);
    n.filtered = true;
    n.filter.set(type, freq, type == Biquad::Type::Bandpass ? 1.0f : kWebAudioQ);
  }

  // One bar: the chord, the bass, and a lazy beat with swung hi-hats.
  void bar() {
    static const float kRoots[4] = {87.31f, 82.41f, 73.42f, 65.41f};
    static const float kKeysHz[4][4] = {{220, 261.63f, 329.63f, 392},
                                        {196, 246.94f, 293.66f, 440},
                                        {174.61f, 220, 261.63f, 329.63f},
                                        {164.81f, 196, 246.94f, 293.66f}};
    const int c = chord_++ % 4;
    keys(kKeysHz[c], 0, 0.035f);
    keys(kKeysHz[c], kBeat * 2.5f, 0.018f);
    bass(kRoots[c], 0, kBeat * 1.6f);
    bass(kRoots[c], kBeat * 2.5f, kBeat * 0.9f);
    bass(kRoots[c] * 1.5f, kBeat * 3.5f, kBeat * 0.45f);
    kick(0, 0.32f);
    kick(kBeat * 1.5f, 0.16f);
    kick(kBeat * 2, 0.26f);
    for (int b : {1, 3}) hiss(b * kBeat, 0.09f, 0.2f, Biquad::Type::Bandpass, 1800);
    for (int e = 0; e < 8; ++e) {
      const float swing = e % 2 ? kBeat * 0.12f : 0;
      hiss(e * kBeat / 2 + swing, 0.012f + random_.uniform() * 0.01f, 0.05f, Biquad::Type::Highpass, 7000);
    }
  }

  Random random_;
  Lfo tape_, tremolo_;
  Biquad soft_, low_, dull_;
  NotePool<96> notes_;
  int chord_ = 0;
  uint32_t untilBar_;
};

}  // namespace

std::unique_ptr<Soundscape> Soundscape::make(SoundscapeKind kind, uint32_t seed) {
  switch (kind) {
    case SoundscapeKind::Chord: return std::make_unique<Chord>(seed);
    case SoundscapeKind::Deep: return std::make_unique<Deep>(seed);
    case SoundscapeKind::Spheres: return std::make_unique<Spheres>(seed);
    case SoundscapeKind::MusicBox: return std::make_unique<MusicBox>(seed);
    case SoundscapeKind::Lofi: return std::make_unique<Lofi>(seed);
  }
  return nullptr;
}

}  // namespace drehklang::selfcare
