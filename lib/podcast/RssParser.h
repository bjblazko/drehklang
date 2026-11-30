#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace drehklang::podcast {

// One episode as the feed describes it.
struct FeedItem {
  std::string guid, title, enclosureUrl, mimeType;
  int64_t publishedUnix = 0;
  uint64_t lengthBytes = 0;
  uint32_t durationSeconds = 0;
};

struct FeedChannel {
  std::string title, imageUrl;
};

// RSS 2.0 (with the iTunes namespace) read as a stream: feeds reach several
// MB, so the parser is fed chunks as they arrive and keeps only the fields
// it reports, each capped at kMaxField bytes. Descriptions and show notes
// are never stored. Items without an enclosure (blog posts) are skipped;
// an item without a guid is identified by its enclosure URL.
class RssParser {
 public:
  static constexpr size_t kMaxField = 512;
  // An enclosure URL is kept whole or not at all: a cut one would be a
  // download that fails every session. Tracker chains make them long.
  static constexpr size_t kMaxUrl = 2048;

  explicit RssParser(std::function<void(const FeedItem &)> onItem);
  void feed(const char *data, size_t len);
  // Reports nothing more; call when the stream ended.
  void finish();
  const FeedChannel &channel() const { return channel_; }

 private:
  enum class Mode : uint8_t { Text, Markup, CData, Comment };
  enum class Field : uint8_t { None, ChannelTitle, ChannelImageUrl, Title, Guid, PubDate, Duration };

  void onChar(char c);
  void onMarkupEnd();
  void startElement(const std::string &name, const std::string &tag);
  void endElement(const std::string &name);
  void flushText();
  void appendCapped(std::string &out, const std::string &text);
  Field fieldFor(const std::string &name) const;
  void finishField();

  std::function<void(const FeedItem &)> onItem_;
  FeedChannel channel_;
  FeedItem item_;
  bool inItem_ = false;
  std::vector<std::string> stack_;
  Mode mode_ = Mode::Text;
  std::string markup_;
  std::string pendingText_;
  std::string capture_;
  Field field_ = Field::None;
  size_t fieldDepth_ = 0;
  size_t channelDepth_ = 0;
  size_t itemDepth_ = 0;
  bool itunesImage_ = false;
  char quote_ = 0;
};

}  // namespace drehklang::podcast
