#pragma once

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace drehklang::podcast {

inline constexpr const char *kPodcastRoot = "/Podcasts";
// A FAT name component of at most this many bytes (before the extension).
inline constexpr size_t kMaxNameBytes = 100;

// Characters FAT refuses, and control characters, become '_'; the result
// is cut to kMaxNameBytes on a UTF-8 boundary and loses trailing dots and
// spaces (Windows and FAT drop them, which would break the name).
inline std::string fatSafe(std::string_view text) {
  std::string out;
  for (char c : text) {
    const auto u = static_cast<unsigned char>(c);
    out += (u < 0x20 || std::string_view("\\/:*?\"<>|").find(c) != std::string_view::npos) ? '_' : c;
  }
  if (out.size() > kMaxNameBytes) {
    size_t cut = kMaxNameBytes;
    while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
    out.resize(cut);
  }
  while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
  return out;
}

// The audio extension an episode is saved with: the URL's own when it is
// a known audio one, else from the MIME type, else mp3.
inline std::string audioExtension(std::string_view url, std::string_view mime) {
  url = url.substr(0, url.find_first_of("?#"));
  std::string_view last = url.substr(url.rfind('/') + 1);
  const size_t dot = last.rfind('.');
  if (dot != std::string_view::npos) {
    std::string ext(last.substr(dot + 1));
    for (char &c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char *known : {"mp3", "m4a", "aac", "ogg", "oga", "opus", "flac", "wav", "mp4"}) {
      if (ext == known) return ext;
    }
  }
  if (mime == "audio/mp4" || mime == "audio/x-m4a" || mime == "audio/m4a") return "m4a";
  if (mime == "audio/ogg") return "ogg";
  if (mime == "audio/opus") return "opus";
  if (mime == "audio/aac") return "aac";
  return "mp3";
}

// "YYYY-MM-DD" (UTC) of unix seconds.
inline std::string isoDate(int64_t unixSeconds) {
  int64_t z = (unixSeconds >= 0 ? unixSeconds : unixSeconds - 86399) / 86400 + 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  const unsigned d = doy - (153 * mp + 2) / 5 + 1;
  const unsigned m = mp < 10 ? mp + 3 : mp - 9;
  const int64_t y = static_cast<int64_t>(yoe) + era * 400 + (m <= 2);
  char out[16];
  std::snprintf(out, sizeof(out), "%04lld-%02u-%02u", static_cast<long long>(y), m, d);
  return out;
}

// "/Podcasts/<podcast>/<YYYY-MM-DD> <title>.<ext>"
inline std::string episodePath(std::string_view podcastTitle, int64_t publishedUnix,
                               std::string_view title, std::string_view url, std::string_view mime) {
  std::string folder = fatSafe(podcastTitle);
  if (folder.empty()) folder = "Podcast";
  std::string name = fatSafe(isoDate(publishedUnix) + " " + std::string(title));
  return std::string(kPodcastRoot) + "/" + folder + "/" + name + "." + audioExtension(url, mime);
}

}  // namespace drehklang::podcast
