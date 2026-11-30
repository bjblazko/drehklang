#include "RssDates.h"

#include <cctype>
#include <cstring>
#include <vector>

namespace drehklang::podcast {

namespace {

std::vector<std::string_view> tokens(std::string_view text) {
  std::vector<std::string_view> out;
  size_t i = 0;
  while (i < text.size()) {
    while (i < text.size() && (std::isspace(static_cast<unsigned char>(text[i])) || text[i] == ',')) ++i;
    size_t start = i;
    while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i])) && text[i] != ',') ++i;
    if (i > start) out.push_back(text.substr(start, i - start));
  }
  return out;
}

bool number(std::string_view s, int64_t &out) {
  if (s.empty() || s.size() > 9) return false;
  out = 0;
  for (char c : s) {
    if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    out = out * 10 + (c - '0');
  }
  return true;
}

int monthOf(std::string_view s) {
  static const char *kMonths[] = {"jan", "feb", "mar", "apr", "may", "jun",
                                  "jul", "aug", "sep", "oct", "nov", "dec"};
  if (s.size() < 3) return 0;
  char m[4] = {};
  for (int i = 0; i < 3; ++i) m[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
  for (int i = 0; i < 12; ++i) {
    if (std::strcmp(m, kMonths[i]) == 0) return i + 1;
  }
  return 0;
}

// Seconds east of UTC, or false for an unknown zone.
bool zoneOffset(std::string_view z, int64_t &seconds) {
  seconds = 0;
  if (z.empty() || z == "GMT" || z == "UT" || z == "UTC" || z == "Z") return true;
  if ((z[0] == '+' || z[0] == '-') && z.size() == 5) {
    int64_t hhmm = 0;
    if (!number(z.substr(1), hhmm)) return false;
    seconds = (hhmm / 100 * 3600 + hhmm % 100 * 60) * (z[0] == '-' ? -1 : 1);
    return true;
  }
  struct Named { const char *name; int hours; };
  static const Named kZones[] = {{"EST", -5}, {"EDT", -4}, {"CST", -6}, {"CDT", -5},
                                 {"MST", -7}, {"MDT", -6}, {"PST", -8}, {"PDT", -7}};
  for (const auto &zone : kZones) {
    if (z == zone.name) {
      seconds = zone.hours * 3600;
      return true;
    }
  }
  return false;
}

}  // namespace

int64_t daysFromCivil(int64_t y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

int64_t parseRfc822(std::string_view text) {
  auto t = tokens(text);
  size_t i = 0;
  if (i < t.size() && !t[i].empty() && std::isalpha(static_cast<unsigned char>(t[i][0]))) ++i;
  if (t.size() < i + 4) return 0;
  int64_t day = 0;
  int64_t year = 0;
  int month = monthOf(t[i + 1]);
  if (!number(t[i], day) || month == 0 || !number(t[i + 2], year)) return 0;
  if (year < 100) year += 2000;
  std::string_view clock = t[i + 3];
  int64_t hh = 0, mm = 0, ss = 0;
  size_t c1 = clock.find(':');
  size_t c2 = clock.find(':', c1 + 1);
  if (c1 == std::string_view::npos || !number(clock.substr(0, c1), hh)) return 0;
  if (!number(clock.substr(c1 + 1, c2 == std::string_view::npos ? std::string_view::npos : c2 - c1 - 1), mm)) return 0;
  if (c2 != std::string_view::npos && !number(clock.substr(c2 + 1), ss)) return 0;
  int64_t offset = 0;
  if (!zoneOffset(t.size() > i + 4 ? t[i + 4] : std::string_view{}, offset)) return 0;
  if (day < 1 || day > 31 || hh > 23 || mm > 59 || ss > 60) return 0;
  return daysFromCivil(year, static_cast<unsigned>(month), static_cast<unsigned>(day)) * 86400 +
         hh * 3600 + mm * 60 + ss - offset;
}

uint32_t parseDuration(std::string_view text) {
  while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
  while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
  size_t dot = text.find('.');
  if (dot != std::string_view::npos) text = text.substr(0, dot);
  int64_t total = 0;
  int parts = 0;
  while (!text.empty()) {
    size_t colon = text.find(':');
    int64_t value = 0;
    if (!number(text.substr(0, colon), value) || ++parts > 3) return 0;
    total = total * 60 + value;
    text = colon == std::string_view::npos ? std::string_view{} : text.substr(colon + 1);
  }
  return static_cast<uint32_t>(total);
}

}  // namespace drehklang::podcast
