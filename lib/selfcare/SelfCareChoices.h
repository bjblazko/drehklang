#pragma once

// What Self care's screens show and how the knob steps its choices: levels
// in kanso's 5 % steps, kanso's timer steps, and the words for each choice.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "Noise.h"
#include "Soundscapes.h"

namespace drehklang::selfcare {

inline float stepLevel(float level, int detents) {
  const int steps = std::clamp(static_cast<int>(std::lround(level * 20)) + detents, 0, 20);
  return steps / 20.0f;
}

inline std::string levelLabel(float level) { return std::to_string(std::lround(level * 100)) + " %"; }

// sounds.js: endless, or 15-90 minutes.
inline constexpr int kTimerSteps[] = {0, 15, 30, 45, 60, 90};

inline int stepTimer(int minutes, int detents) {
  int at = 0;
  for (int i = 0; i < 6; ++i) {
    if (std::abs(kTimerSteps[i] - minutes) < std::abs(kTimerSteps[at] - minutes)) at = i;
  }
  return kTimerSteps[std::clamp(at + detents, 0, 5)];
}

inline std::string timerLabel(int minutes) { return minutes == 0 ? "Endless" : std::to_string(minutes) + " min"; }

inline const char *noiseLabel(NoiseKind kind) {
  static const char *kNames[] = {"White", "Pink", "Brown", "Waves"};
  return kNames[static_cast<int>(kind)];
}

inline const char *soundscapeLabel(SoundscapeKind kind) {
  static const char *kNames[] = {"Chord", "Deep", "Spheres", "Music box", "Lofi"};
  return kNames[static_cast<int>(kind)];
}

// kanso's groups: Für zwischendurch, Für bestimmte Momente, Zum Einschlafen.
inline const char *groupLabel(const std::string &group) {
  if (group == "day") return "In between";
  if (group == "moment") return "Moments";
  if (group == "sleep") return "Falling asleep";
  return "";
}

// m:ss, rounded up as kanso's clock; "Endless" for -1.
inline std::string remainingLabel(float seconds) {
  if (seconds < 0) return "Endless";
  const int s = static_cast<int>(std::ceil(seconds));
  char text[16];
  std::snprintf(text, sizeof(text), "%d:%02d", s / 60, s % 60);
  return text;
}

}  // namespace drehklang::selfcare
