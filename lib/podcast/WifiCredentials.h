#pragma once

#include <cctype>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ByteCodec.h"

namespace drehklang::podcast {

// The one WLAN the podcast sessions use. It arrives as /wifi.txt on the
// card ("ssid=..." and "password=..." lines) and, once a connection with it
// worked, lives in NVS instead and the file is deleted (design doc).
struct WifiCredentials {
  std::string ssid;
  std::string password;
};

// The NVS key the credentials are stored under, and the card file they
// arrive in.
inline constexpr const char *kWifiKey = "podwifi";
inline constexpr const char *kWifiFile = "/wifi.txt";

// Keys are case-insensitive; a value is everything after the first '='
// (spaces kept: they can be part of a password). No ssid: nothing.
inline std::optional<WifiCredentials> parseWifiTxt(std::string_view text) {
  WifiCredentials creds;
  while (!text.empty()) {
    size_t nl = text.find('\n');
    std::string_view line = text.substr(0, nl);
    text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    size_t eq = line.find('=');
    if (eq == std::string_view::npos) continue;
    std::string key(line.substr(0, eq));
    for (char &c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    while (!key.empty() && std::isspace(static_cast<unsigned char>(key.back()))) key.pop_back();
    if (key == "ssid") creds.ssid = std::string(line.substr(eq + 1));
    if (key == "password") creds.password = std::string(line.substr(eq + 1));
  }
  if (creds.ssid.empty()) return std::nullopt;
  return creds;
}

inline std::vector<uint8_t> encode(const WifiCredentials &creds) {
  ByteWriter w;
  w.u8(1);
  w.str(creds.ssid);
  w.str(creds.password);
  return w.take();
}

inline std::optional<WifiCredentials> decodeWifi(const std::vector<uint8_t> &bytes) {
  ByteReader r(bytes);
  if (r.u8() != 1) return std::nullopt;
  WifiCredentials creds;
  creds.ssid = r.str();
  creds.password = r.str();
  if (!r.ok() || !r.atEnd() || creds.ssid.empty()) return std::nullopt;
  return creds;
}

}  // namespace drehklang::podcast
