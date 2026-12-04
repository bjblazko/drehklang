#pragma once

// Ported from Hüpattl! Kanso (github.com/bjblazko/kanso, Apache-2.0,
// Copyright 2026 The Hüpattl! Kanso Authors), web/static/js/soundscape.js, pads.js, lofi.js, synth.js:
// rewritten in C++ for the device; see THIRD-PARTY.md.

// The soundscape layer of Sounds: kanso's five (web/static/js/pads.js,
// soundscape.js, lofi.js) -- the chord with chimes, a deep drone, spheres,
// a music box, and lofi with bass -- with kanso's pitches, envelopes, slow
// movements and loudness trims. Each renders stereo floats, already
// trimmed so switching keeps about the chord's loudness.

#include <cstddef>
#include <cstdint>
#include <memory>

namespace drehklang::selfcare {

// Stored in NVS: append only.
enum class SoundscapeKind : uint8_t { Chord, Deep, Spheres, MusicBox, Lofi };

class Soundscape {
 public:
  virtual ~Soundscape() = default;
  static std::unique_ptr<Soundscape> make(SoundscapeKind kind, uint32_t seed);
  // Adds nothing: overwrites `frames` samples of each side.
  virtual void render(float *left, float *right, size_t frames) = 0;
};

}  // namespace drehklang::selfcare
