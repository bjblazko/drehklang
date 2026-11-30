#include "FeedList.h"

#include <cctype>
#include <cstdio>
#include <unordered_set>

#include "XmlText.h"

namespace drehklang::podcast {

namespace {

std::string_view trim(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return s;
}

std::string lower(std::string_view s) {
  std::string out(s);
  for (char &c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}

// The value of attribute `name` inside one tag's text, or empty.
std::string attribute(std::string_view tag, std::string_view name) {
  size_t pos = 0;
  while ((pos = tag.find(name, pos)) != std::string_view::npos) {
    bool startsWord = pos > 0 && std::isspace(static_cast<unsigned char>(tag[pos - 1]));
    size_t eq = pos + name.size();
    while (eq < tag.size() && std::isspace(static_cast<unsigned char>(tag[eq]))) ++eq;
    if (startsWord && eq < tag.size() && tag[eq] == '=') {
      size_t q = eq + 1;
      while (q < tag.size() && std::isspace(static_cast<unsigned char>(tag[q]))) ++q;
      if (q < tag.size() && (tag[q] == '"' || tag[q] == '\'')) {
        size_t end = tag.find(tag[q], q + 1);
        if (end == std::string_view::npos) return {};
        return decodeEntities(tag.substr(q + 1, end - q - 1));
      }
    }
    pos += name.size();
  }
  return {};
}

}  // namespace

std::string normalizeFeedUrl(std::string_view url) {
  url = trim(url);
  size_t schemeEnd = url.find("://");
  if (schemeEnd == std::string_view::npos) return std::string(url);
  std::string scheme = lower(url.substr(0, schemeEnd));
  if (scheme == "https") scheme = "http";
  std::string_view rest = url.substr(schemeEnd + 3);
  size_t hostEnd = rest.find_first_of("/?#");
  std::string_view host = rest.substr(0, hostEnd);
  std::string_view tail = hostEnd == std::string_view::npos ? std::string_view{} : rest.substr(hostEnd);
  return scheme + "://" + lower(host) + std::string(tail);
}

std::vector<std::string> parseFeedsTxt(std::string_view text) {
  std::vector<std::string> urls;
  while (!text.empty()) {
    size_t nl = text.find('\n');
    std::string_view line = trim(text.substr(0, nl));
    text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
    if (!line.empty() && line.front() != '#') urls.emplace_back(line);
  }
  return urls;
}

std::vector<std::string> parseOpml(std::string_view xml) {
  std::vector<std::string> urls;
  size_t pos = 0;
  while ((pos = xml.find("<outline", pos)) != std::string_view::npos) {
    size_t end = xml.find('>', pos);
    if (end == std::string_view::npos) break;
    std::string url = attribute(xml.substr(pos, end - pos), "xmlUrl");
    if (!url.empty()) urls.push_back(std::string(trim(url)));
    pos = end;
  }
  return urls;
}

std::vector<std::string> mergeFeeds(const std::vector<std::vector<std::string>> &sources) {
  std::vector<std::string> merged;
  std::unordered_set<std::string> seen;
  for (const auto &source : sources) {
    for (const auto &url : source) {
      if (seen.insert(normalizeFeedUrl(url)).second) merged.push_back(url);
    }
  }
  return merged;
}

uint32_t fnv1a32(std::string_view text) {
  uint32_t hash = 2166136261u;
  for (char c : text) {
    hash ^= static_cast<uint8_t>(c);
    hash *= 16777619u;
  }
  return hash;
}

std::string stateFileName(std::string_view feedUrl) {
  char name[40];
  std::snprintf(name, sizeof(name), "/drehklang/podcasts/%08x.pod",
                static_cast<unsigned>(fnv1a32(normalizeFeedUrl(feedUrl))));
  return name;
}

}  // namespace drehklang::podcast
