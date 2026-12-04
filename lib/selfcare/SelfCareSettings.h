#pragma once

// Self care's choices, kept in NVS: the voice and language of the
// meditations, the sounds and their levels, the timer, and which
// meditation (if any) comes before the sounds.

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "KeyValueStore.h"
#include "Session.h"

namespace drehklang::selfcare {

class SelfCareSettings {
 public:
  explicit SelfCareSettings(playback::KeyValueStore &store) : store_(store) {}

  void begin() {
    uint8_t v = 0;
    if (store_.getU8("scvoice", v)) voice_ = v;
    if (store_.getU8("sclang", v)) language_ = v;
    if (store_.getU8("scnoise", v) && v <= static_cast<uint8_t>(NoiseKind::Waves)) sounds_.noise = NoiseKind(v);
    if (store_.getU8("scnoisel", v)) sounds_.noiseLevel = fromSteps(v);
    if (store_.getU8("scscape", v) && v <= static_cast<uint8_t>(SoundscapeKind::Lofi)) sounds_.scape = SoundscapeKind(v);
    if (store_.getU8("scscapel", v)) sounds_.scapeLevel = fromSteps(v);
    if (store_.getU8("sctimer", v)) sounds_.timerMinutes = v;
    if (store_.getU8("scfirst", v)) first_ = v == kNone ? -1 : v;
  }

  int voice() const { return voice_; }        // 0 Lyra, 1 Orion
  int language() const { return language_; }  // 0 de, 1 en
  const SoundsChoice &sounds() const { return sounds_; }
  int firstMeditation() const { return first_; }  // -1: none

  void setVoice(int v) { store_.setU8("scvoice", static_cast<uint8_t>(voice_ = v)); }
  void setLanguage(int l) { store_.setU8("sclang", static_cast<uint8_t>(language_ = l)); }
  void setFirstMeditation(int m) {
    first_ = m;
    store_.setU8("scfirst", m < 0 ? kNone : static_cast<uint8_t>(m));
  }
  void setSounds(const SoundsChoice &c) {
    sounds_ = c;
    store_.setU8("scnoise", static_cast<uint8_t>(c.noise));
    store_.setU8("scnoisel", toSteps(c.noiseLevel));
    store_.setU8("scscape", static_cast<uint8_t>(c.scape));
    store_.setU8("scscapel", toSteps(c.scapeLevel));
    store_.setU8("sctimer", static_cast<uint8_t>(c.timerMinutes));
  }

 private:
  static constexpr uint8_t kNone = 255;
  // kanso's sliders move in steps of 0.05.
  static uint8_t toSteps(float level) { return static_cast<uint8_t>(std::lround(std::clamp(level, 0.0f, 1.0f) * 20)); }
  static float fromSteps(uint8_t steps) { return std::min<uint8_t>(steps, 20) / 20.0f; }

  playback::KeyValueStore &store_;
  int voice_ = 0, language_ = 0, first_ = -1;
  SoundsChoice sounds_;
};

}  // namespace drehklang::selfcare
