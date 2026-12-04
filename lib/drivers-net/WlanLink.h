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
  // Sets the system clock -- from a feed server's Date header; there is no
  // NTP, so nothing leaves the device for the time -- and it holds across
  // the session's restart. 0 (unknown) leaves it alone.
  static void setClock(int64_t unixSeconds);
  void off();
};

}  // namespace drehklang::drivers
