#pragma once

// What Self care plays: a meditation, sounds (a noise layer and a
// soundscape, each at its own level), or a meditation followed by the
// sounds fading in -- with kanso's sleep timer, which fades out over the
// last minute (sounds.js). Renders interleaved stereo int16.
//
// Not thread-safe: the device calls start/stop/setLevels and render under
// one lock (ToneOutput). Everything that allocates happens in start*().

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "Meditation.h"
#include "Noise.h"
#include "Soundscapes.h"

namespace drehklang::selfcare {

struct SoundsChoice {
  NoiseKind noise = NoiseKind::Pink;
  float noiseLevel = 0.6f;  // kanso's defaults
  SoundscapeKind scape = SoundscapeKind::Chord;
  float scapeLevel = 0.5f;
  int timerMinutes = 30;  // 0: endless
};

class Session {
 public:
  enum class Phase { Idle, Meditation, Sounds, Ending };

  static constexpr float kFadeInSeconds = 5;    // sounds after a meditation (ours)
  static constexpr float kTimerFadeSeconds = 60;  // sounds.js
  static constexpr float kStopSeconds = 0.5f;   // no click (ours)

  explicit Session(uint32_t seed = 1) : seed_(seed) {
    // Builds the sine table now, on the caller's (main loop's) time: on the
    // audio task its first use cost ~1 ms of one chunk.
    (void)sine(0);
  }

  void startMeditation(std::unique_ptr<MeditationPlayer> player, std::optional<SoundsChoice> after);
  void startSounds(const SoundsChoice &choice);
  void setLevels(float noise, float scape);
  void stop();

  void render(int16_t *interleaved, size_t frames);

  Phase phase() const { return phase_; }
  // Meditation: what is left of it; sounds: of the timer, -1 when endless;
  // otherwise 0.
  float remainingSeconds() const;

 private:
  void prepareSounds(const SoundsChoice &choice);
  void beginSounds(bool fadeIn);
  float soundsGain() const;

  uint32_t seed_;
  Phase phase_ = Phase::Idle;
  std::unique_ptr<MeditationPlayer> meditation_;
  bool soundsFollow_ = false;
  std::unique_ptr<NoiseLayer> noise_;
  std::unique_ptr<Soundscape> scape_;
  SoundsChoice choice_;
  float noiseLevel_ = 0, scapeLevel_ = 0;      // as last rendered, ramped towards the choice
  uint64_t soundsT_ = 0;                        // samples since the sounds began
  bool fadeIn_ = false;
  uint32_t stopLeft_ = 0;
  float stopFrom_ = 1;
  std::vector<float> a_, b_, c_, d_;            // work buffers, sized once
};

}  // namespace drehklang::selfcare
