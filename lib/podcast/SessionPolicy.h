#pragma once

#include <cstdint>

namespace drehklang::podcast {

// When a podcast session (WLAN up, downloads, restart) may run: only when
// the user asks for one -- "Update now", or "Load it now?" on an episode.
// It stops the music and ends in a restart, so it never starts by itself
// (it used to after boot and every 6 h, and asked while music played;
// user, 2026-12-09), and never over the USB drive, a game or a film.

inline constexpr uint8_t kMinBatteryPercent = 20;

struct SessionInputs {
  bool haveCredentials = false;
  bool haveFeeds = false;
  bool usbExported = false;
  // A game, film, the dictaphone or the tone generator: they own the DAC
  // or the panel, and a restart would throw the user out of them.
  bool exclusiveScreenOpen = false;
  bool charging = false;
  // "Update now" or "Load it now?" was tapped.
  bool manualRequest = false;
  uint8_t batteryPercent = 100;
};

enum class SessionDecision : uint8_t { No, Start };

inline SessionDecision decide(const SessionInputs &in) {
  if (!in.manualRequest) return SessionDecision::No;
  if (!in.haveCredentials || !in.haveFeeds || in.usbExported || in.exclusiveScreenOpen) {
    return SessionDecision::No;
  }
  if (in.batteryPercent < kMinBatteryPercent && !in.charging) return SessionDecision::No;
  return SessionDecision::Start;
}

}  // namespace drehklang::podcast
