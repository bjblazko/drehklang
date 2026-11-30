#pragma once

#include <cctype>
#include <string>
#include <string_view>

namespace drehklang::podcast {

inline bool isHttps(std::string_view url) {
  if (url.size() < 8) return false;
  for (size_t i = 0; i < 8; ++i) {
    if (std::tolower(static_cast<unsigned char>(url[i])) != "https://"[i]) return false;
  }
  return true;
}

// Where a redirect's Location points, given the URL that answered with it:
// absolute, scheme-relative ("//host/x"), host-relative ("/x") or relative
// to the answering URL's folder.
inline std::string resolveUrl(std::string_view base, std::string_view location) {
  const size_t schemeEnd = base.find("://");
  if (location.find("://") != std::string_view::npos || schemeEnd == std::string_view::npos) {
    return std::string(location);
  }
  if (location.substr(0, 2) == "//") return std::string(base.substr(0, schemeEnd + 1)) + std::string(location);
  const size_t pathStart = base.find('/', schemeEnd + 3);
  const std::string_view origin = base.substr(0, pathStart);
  if (!location.empty() && location.front() == '/') return std::string(origin) + std::string(location);
  std::string_view path = pathStart == std::string_view::npos ? std::string_view("/") : base.substr(pathStart);
  path = path.substr(0, path.find_first_of("?#"));
  return std::string(origin) + std::string(path.substr(0, path.rfind('/') + 1)) + std::string(location);
}

}  // namespace drehklang::podcast
