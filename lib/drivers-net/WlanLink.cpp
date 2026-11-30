#include "WlanLink.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <mbedtls/platform.h>

#include <ctime>

namespace drehklang::drivers {

namespace {

void *psramCalloc(size_t count, size_t size) {
  return heap_caps_calloc(count, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

// Anything later than this is a real clock, not the epoch the chip boots
// with (2023-11-14).
constexpr time_t kPlausibleTime = 1700000000;

}  // namespace

bool WlanLink::connect(const podcast::WifiCredentials &creds, uint32_t timeoutMs) {
  // Measured 2026-11-30: with mbedTLS internal a download fails at once
  // (GET -1); in PSRAM the handshake costs ~0.4 KB internal.
  mbedtls_platform_set_calloc_free(psramCalloc, heap_caps_free);
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  WiFi.begin(creds.ssid.c_str(), creds.password.c_str());
  const uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) delay(100);
  return WiFi.status() == WL_CONNECTED;
}

int64_t WlanLink::syncTime(uint32_t timeoutMs) {
  configTime(0, 0, "pool.ntp.org");
  const uint32_t start = millis();
  while (time(nullptr) < kPlausibleTime && millis() - start < timeoutMs) delay(100);
  const time_t now = time(nullptr);
  return now < kPlausibleTime ? 0 : static_cast<int64_t>(now);
}

void WlanLink::off() {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

}  // namespace drehklang::drivers
