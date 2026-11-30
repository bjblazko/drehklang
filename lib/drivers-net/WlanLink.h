#pragma once

#include <cstdint>

#include "WifiCredentials.h"

namespace drehklang::drivers {

// The WLAN for one podcast session (docs/adr/0035). Bringing it up costs
// ~41 KB of internal RAM, 17 KB of which never come back, so a session
// always ends in a restart; nothing else may bring the WLAN up.
class WlanLink {
 public:
  // Moves mbedTLS to PSRAM (the prebuilt core allocates it internally,
  // where it does not fit), starts the network stack and joins `creds`.
  bool connect(const podcast::WifiCredentials &creds, uint32_t timeoutMs = 15000);
  // Unix time from NTP, or 0 when none arrived within the timeout.
  int64_t syncTime(uint32_t timeoutMs = 8000);
  void off();
};

}  // namespace drehklang::drivers
