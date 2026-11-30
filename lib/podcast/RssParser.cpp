#include "RssParser.h"

#include <cctype>
#include <cstdlib>

#include "RssDates.h"
#include "XmlText.h"

namespace drehklang::podcast {

namespace {

// Markup longer than this (an absurd tag) is cut; its end is still found.
constexpr size_t kMaxMarkup = 4096;
// Raw text before entities are decoded: a little room above kMaxField.
constexpr size_t kMaxPendingText = 4 * RssParser::kMaxField;
constexpr size_t kMaxName = 64;

bool endsWith(const std::string &s, const char *tail, size_t n) {
  return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}

std::string trimmed(const std::string &s) {
  size_t a = 0;
  size_t b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

std::string elementName(const std::string &markup, size_t from) {
  size_t end = from;
  while (end < markup.size() && end - from < kMaxName &&
         !std::isspace(static_cast<unsigned char>(markup[end])) && markup[end] != '/' &&
         markup[end] != '>') {
    ++end;
  }
  return markup.substr(from, end - from);
}

}  // namespace

RssParser::RssParser(std::function<void(const FeedItem &)> onItem) : onItem_(std::move(onItem)) {}

void RssParser::feed(const char *data, size_t len) {
  for (size_t i = 0; i < len; ++i) onChar(data[i]);
}

void RssParser::finish() {
  mode_ = Mode::Text;
  markup_.clear();
  pendingText_.clear();
}

void RssParser::onChar(char c) {
  switch (mode_) {
    case Mode::Text:
      if (c == '<') {
        flushText();
        markup_.assign(1, c);
        quote_ = 0;
        mode_ = Mode::Markup;
      } else if (field_ != Field::None && pendingText_.size() < kMaxPendingText) {
        pendingText_ += c;
      }
      return;
    case Mode::Markup:
      if (markup_.size() < kMaxMarkup) markup_ += c;
      if (markup_ == "<![CDATA[") {
        markup_.clear();
        mode_ = Mode::CData;
      } else if (markup_ == "<!--") {
        markup_.clear();
        mode_ = Mode::Comment;
      } else if (markup_.size() > 1 && (markup_[1] == '!' || markup_[1] == '?')) {
        if (c == '>') mode_ = Mode::Text;
      } else if (quote_ != 0) {
        if (c == quote_) quote_ = 0;
      } else if (c == '"' || c == '\'') {
        quote_ = c;
      } else if (c == '>') {
        mode_ = Mode::Text;
        onMarkupEnd();
      }
      return;
    case Mode::CData:
      // markup_ is a window of the last few characters, so "]]>" is found
      // without keeping the section; what leaves the window is content.
      markup_ += c;
      if (endsWith(markup_, "]]>", 3)) {
        if (field_ != Field::None) appendCapped(capture_, markup_.substr(0, markup_.size() - 3));
        markup_.clear();
        mode_ = Mode::Text;
      } else if (markup_.size() > 3) {
        if (field_ != Field::None) appendCapped(capture_, markup_.substr(0, 1));
        markup_.erase(0, 1);
      }
      return;
    case Mode::Comment:
      markup_ += c;
      if (endsWith(markup_, "-->", 3)) {
        markup_.clear();
        mode_ = Mode::Text;
      } else if (markup_.size() > 3) {
        markup_.erase(0, 1);
      }
      return;
  }
}

void RssParser::onMarkupEnd() {
  if (markup_.size() > 1 && markup_[1] == '/') {
    endElement(elementName(markup_, 2));
    return;
  }
  const bool selfClosing = endsWith(markup_, "/>", 2);
  const std::string name = elementName(markup_, 1);
  startElement(name, markup_);
  if (selfClosing) endElement(name);
}

void RssParser::startElement(const std::string &name, const std::string &tag) {
  stack_.push_back(name);
  const size_t depth = stack_.size();
  if (name == "channel" && channelDepth_ == 0) {
    channelDepth_ = depth;
    return;
  }
  if (channelDepth_ == 0) return;
  if (!inItem_ && name == "item" && depth == channelDepth_ + 1) {
    inItem_ = true;
    itemDepth_ = depth;
    item_ = FeedItem{};
    return;
  }
  if (inItem_ && depth == itemDepth_ + 1 && name == "enclosure" && item_.enclosureUrl.empty()) {
    std::string url = xmlAttribute(tag, "url");
    if (url.size() <= kMaxUrl) item_.enclosureUrl = std::move(url);
    appendCapped(item_.mimeType, xmlAttribute(tag, "type"));
    item_.lengthBytes = std::strtoull(xmlAttribute(tag, "length").c_str(), nullptr, 10);
    return;
  }
  if (!inItem_ && depth == channelDepth_ + 1 && name == "itunes:image") {
    std::string href = xmlAttribute(tag, "href");
    if (!href.empty()) {
      channel_.imageUrl.clear();
      appendCapped(channel_.imageUrl, href);
      itunesImage_ = true;
    }
    return;
  }
  if (field_ == Field::None) {
    Field field = fieldFor(name);
    if (field != Field::None) {
      field_ = field;
      fieldDepth_ = depth;
      capture_.clear();
      pendingText_.clear();
    }
  }
}

RssParser::Field RssParser::fieldFor(const std::string &name) const {
  const size_t depth = stack_.size();
  if (inItem_) {
    if (depth != itemDepth_ + 1) return Field::None;
    if (name == "title") return Field::Title;
    if (name == "guid") return Field::Guid;
    if (name == "pubDate") return Field::PubDate;
    if (name == "itunes:duration") return Field::Duration;
    return Field::None;
  }
  if (depth == channelDepth_ + 1 && name == "title") return Field::ChannelTitle;
  if (depth == channelDepth_ + 2 && name == "url" && stack_[depth - 2] == "image" && !itunesImage_) {
    return Field::ChannelImageUrl;
  }
  return Field::None;
}

void RssParser::endElement(const std::string &name) {
  if (field_ != Field::None && stack_.size() == fieldDepth_) finishField();
  if (inItem_ && stack_.size() == itemDepth_ && name == "item") {
    inItem_ = false;
    if (!item_.enclosureUrl.empty()) {
      if (item_.guid.empty()) item_.guid = item_.enclosureUrl;
      onItem_(item_);
    }
  }
  if (!stack_.empty()) stack_.pop_back();
}

void RssParser::flushText() {
  if (field_ != Field::None && !pendingText_.empty()) {
    appendCapped(capture_, decodeEntities(pendingText_));
  }
  pendingText_.clear();
}

void RssParser::appendCapped(std::string &out, const std::string &text) {
  if (out.size() >= kMaxField) return;
  size_t take = std::min(text.size(), kMaxField - out.size());
  // Never cut a UTF-8 sequence in half: back off over continuation bytes.
  if (take < text.size()) {
    while (take > 0 && (static_cast<unsigned char>(text[take]) & 0xC0) == 0x80) --take;
  }
  out.append(text, 0, take);
}

void RssParser::finishField() {
  flushText();
  std::string value = trimmed(capture_);
  switch (field_) {
    case Field::ChannelTitle: channel_.title = value; break;
    case Field::ChannelImageUrl: channel_.imageUrl = value; break;
    case Field::Title: item_.title = value; break;
    case Field::Guid: item_.guid = value; break;
    case Field::PubDate: item_.publishedUnix = parseRfc822(value); break;
    case Field::Duration: item_.durationSeconds = parseDuration(value); break;
    case Field::None: break;
  }
  field_ = Field::None;
  capture_.clear();
}

}  // namespace drehklang::podcast
