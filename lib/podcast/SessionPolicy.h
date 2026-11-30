#pragma once

#include <cstdint>

namespace drehklang::podcast {

// When a podcast session (WLAN up, downloads, restart) may run. A session
// stops the music and ends in a restart, so it waits for a quiet device,
// asks first when something is playing, and never runs over the USB drive,
// a game or a film. See the design doc, "When a session runs".

inline constexpr uint32_t kIdleBeforeSessionMs = 30000;
inline constexpr uint32_t kIntervalMs = 6u * 3600u * 1000u;
inline constexpr uint8_t kMinBatteryPercent = 20;
// msSinceLastSession when none ran since boot (and the boot was not a
// session's own restart).
inline constexpr uint32_t kNoSessionYet = UINT32_MAX;

struct SessionInputs {
  uint32_t msSinceBoot = 0;
  uint32_t msSinceLastInput = 0;
  uint32_t msSinceLastSession = kNoSessionYet;
  bool haveCredentials = false;
  bool haveFeeds = false;
  bool usbExported = false;
  // A game, film, the dictaphone or the tone generator: they own the DAC
  // or the panel, and a restart would throw the user out of them.
  bool exclusiveScreenOpen = false;
  bool playing = false;
  bool charging = false;
  // "Update now" was tapped.
  bool manualRequest = false;
  // The previous attempt could not reach the WLAN: probably away from
  // home, so music is not interrupted to ask.
  bool lastSessionFoundNoNetwork = false;
  uint8_t batteryPercent = 100;
};

enum class SessionDecision : uint8_t { No, Start, Ask };

inline SessionDecision decide(const SessionInputs &in) {
  if (!in.haveCredentials || !in.haveFeeds || in.usbExported || in.exclusiveScreenOpen) {
    return SessionDecision::No;
  }
  if (in.batteryPercent < kMinBatteryPercent && !in.charging) return SessionDecision::No;
  const bool due = in.manualRequest ||
                   (in.msSinceLastSession >= kIntervalMs && in.msSinceLastInput >= kIdleBeforeSessionMs &&
                    in.msSinceBoot >= kIdleBeforeSessionMs);
  if (!due) return SessionDecision::No;
  if (in.playing) {
    return in.lastSessionFoundNoNetwork && !in.manualRequest ? SessionDecision::No : SessionDecision::Ask;
  }
  return SessionDecision::Start;
}

}  // namespace drehklang::podcast
