#pragma once

#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>

namespace drehklang::podcast {

// Appends a code point as UTF-8. Out-of-range values become U+FFFD.
inline void appendUtf8(std::string &out, uint32_t cp) {
  if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

// The text of one XML entity reference without '&' and ';' ("amp",
// "#228", "#xE4") appended as UTF-8. False for a name XML does not
// predefine; feeds only use the five and numeric ones.
inline bool appendEntity(std::string &out, std::string_view name) {
  if (name == "amp") out += '&';
  else if (name == "lt") out += '<';
  else if (name == "gt") out += '>';
  else if (name == "quot") out += '"';
  else if (name == "apos") out += '\'';
  else if (name.size() > 1 && name[0] == '#') {
    bool hex = name[1] == 'x' || name[1] == 'X';
    std::string_view digits = name.substr(hex ? 2 : 1);
    if (digits.empty() || digits.size() > 8) return false;
    uint32_t cp = 0;
    for (char c : digits) {
      int v = (c >= '0' && c <= '9') ? c - '0'
              : (hex && c >= 'a' && c <= 'f') ? c - 'a' + 10
              : (hex && c >= 'A' && c <= 'F') ? c - 'A' + 10
                                                : -1;
      if (v < 0) return false;
      cp = cp * (hex ? 16 : 10) + static_cast<uint32_t>(v);
    }
    appendUtf8(out, cp);
  } else {
    return false;
  }
  return true;
}

// Text with entity references replaced. An unknown or unterminated
// reference is kept as written.
inline std::string decodeEntities(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '&') {
      size_t end = text.find(';', i + 1);
      if (end != std::string_view::npos && end - i <= 10 &&
          appendEntity(out, text.substr(i + 1, end - i - 1))) {
        i = end;
        continue;
      }
    }
    out += text[i];
  }
  return out;
}

// The value of attribute `name` inside one tag's text ("enclosure url=..."),
// entities decoded; empty when the tag has no such attribute.
inline std::string xmlAttribute(std::string_view tag, std::string_view name) {
  auto space = [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };
  size_t pos = 0;
  while ((pos = tag.find(name, pos)) != std::string_view::npos) {
    bool startsWord = pos > 0 && space(tag[pos - 1]);
    size_t eq = pos + name.size();
    while (eq < tag.size() && space(tag[eq])) ++eq;
    if (startsWord && eq < tag.size() && tag[eq] == '=') {
      size_t q = eq + 1;
      while (q < tag.size() && space(tag[q])) ++q;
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

}  // namespace drehklang::podcast
