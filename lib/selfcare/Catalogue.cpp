#include "Catalogue.h"

#include <cstdio>
#include <cstdlib>

namespace drehklang::selfcare {

namespace {

std::vector<std::string> fields(const std::string &line) {
  std::vector<std::string> out;
  size_t from = 0;
  for (;;) {
    const size_t tab = line.find('\t', from);
    out.push_back(line.substr(from, tab == std::string::npos ? std::string::npos : tab - from));
    if (tab == std::string::npos) return out;
    from = tab + 1;
  }
}

bool number(const std::string &s, float &out) {
  if (s.empty()) return false;
  char *end = nullptr;
  out = std::strtof(s.c_str(), &end);
  return end != nullptr && *end == '\0';
}

}  // namespace

bool parseCatalogue(const std::string &text, Catalogue &out) {
  out = Catalogue{};
  size_t from = 0;
  while (from < text.size()) {
    size_t end = text.find('\n', from);
    if (end == std::string::npos) end = text.size();
    std::string line = text.substr(from, end - from);
    from = end + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) continue;
    const auto f = fields(line);
    if (f[0] == "voice") {
      if (f.size() < 4) return false;
      out.voices.push_back(Voice{f[1], {f[2], f[3]}});
    } else if (f[0] == "med") {
      float minutes = 0, quiet = 0;
      if (f.size() < 7 || !number(f[3], minutes) || !number(f[4], quiet)) return false;
      MeditationInfo m;
      m.id = f[1];
      m.group = f[2];
      m.minutes = static_cast<int>(minutes);
      m.quietEnd = quiet != 0;
      m.title = {f[5], f[6]};
      out.meditations.push_back(m);
    } else if (f[0] == "line") {
      float pause = 0;
      if (out.meditations.empty() || f.size() < 2 || !number(f[1], pause)) return false;
      out.meditations.back().pauses.push_back(pause);
    }
  }
  return true;
}

std::string clipPath(const std::string &voice, int language, const std::string &id, size_t line) {
  char number[8];
  std::snprintf(number, sizeof(number), "%02u", static_cast<unsigned>(line + 1));
  return "/SelfCare/" + voice + (language == 1 ? "/en/" : "/de/") + id + "-" + number + ".wav";
}

}  // namespace drehklang::selfcare
