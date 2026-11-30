#include <unity.h>

#include <string>
#include <vector>

#include "RssDates.h"
#include "RssParser.h"

using namespace drehklang::podcast;

void setUp() {}
void tearDown() {}

namespace {

// Invented feed: no real podcast's text.
const char *kFeed =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<rss version=\"2.0\" xmlns:itunes=\"http://www.itunes.com/dtds/podcast-1.0.dtd\">"
    "<channel>"
    "<title>Das Testpodcast-Kollektiv</title>"
    "<image><url>https://example.org/fallback.jpg</url><title>ignored</title></image>"
    "<itunes:image href=\"https://example.org/cover.jpg\"/>"
    "<item>"
    "<title><![CDATA[Folge 2: Über Äpfel & <Birnen>]]></title>"
    "<guid isPermaLink=\"false\">ep-2</guid>"
    "<pubDate>Tue, 03 Nov 2026 07:30:00 +0100</pubDate>"
    "<enclosure url=\"https://example.org/ep2.mp3?a=1&amp;b=2\" length=\"1234\" type=\"audio/mpeg\"/>"
    "<itunes:duration>1:02:05</itunes:duration>"
    "<description>Lange &lt;b&gt;Beschreibung&lt;/b&gt;</description>"
    "</item>"
    "<item>"
    "<title>Folge 1 &#8211; Anfang &amp; Ende</title>"
    "<pubDate>Mon, 02 Nov 2026 10:00:00 GMT</pubDate>"
    "<enclosure url=\"https://example.org/ep1.m4a\" length=\"99\" type=\"audio/mp4\"></enclosure>"
    "<itunes:duration>3725</itunes:duration>"
    "</item>"
    "<item><title>Nur ein Blogpost</title><guid>blog-1</guid></item>"
    "</channel></rss>";

struct Collected {
  std::vector<FeedItem> items;
};

std::vector<FeedItem> parseAll(const std::string &xml, size_t chunk, FeedChannel *channel = nullptr) {
  std::vector<FeedItem> items;
  RssParser parser([&](const FeedItem &item) { items.push_back(item); });
  for (size_t i = 0; i < xml.size(); i += chunk) {
    parser.feed(xml.data() + i, std::min(chunk, xml.size() - i));
  }
  parser.finish();
  if (channel) *channel = parser.channel();
  return items;
}

}  // namespace

void test_items_arrive_in_feed_order() {
  FeedChannel channel;
  auto items = parseAll(kFeed, 4096, &channel);
  TEST_ASSERT_EQUAL(2, items.size());
  TEST_ASSERT_EQUAL_STRING("ep-2", items[0].guid.c_str());
  TEST_ASSERT_EQUAL_STRING("Das Testpodcast-Kollektiv", channel.title.c_str());
  TEST_ASSERT_EQUAL_STRING("https://example.org/cover.jpg", channel.imageUrl.c_str());
  TEST_ASSERT_EQUAL(1234, items[0].lengthBytes);
  TEST_ASSERT_EQUAL_STRING("audio/mpeg", items[0].mimeType.c_str());
}

void test_cdata_and_entities_are_decoded() {
  auto items = parseAll(kFeed, 4096);
  TEST_ASSERT_EQUAL_STRING("Folge 2: Über Äpfel & <Birnen>", items[0].title.c_str());
  TEST_ASSERT_EQUAL_STRING("https://example.org/ep2.mp3?a=1&b=2", items[0].enclosureUrl.c_str());
  TEST_ASSERT_EQUAL_STRING("Folge 1 \xE2\x80\x93 Anfang & Ende", items[1].title.c_str());
}

void test_item_without_enclosure_is_skipped() {
  for (const auto &item : parseAll(kFeed, 4096)) {
    TEST_ASSERT_TRUE(item.guid != "blog-1");
  }
}

void test_missing_guid_uses_enclosure_url() {
  auto items = parseAll(kFeed, 4096);
  TEST_ASSERT_EQUAL_STRING("https://example.org/ep1.m4a", items[1].guid.c_str());
}

void test_duration_forms() {
  TEST_ASSERT_EQUAL(3725, parseDuration("3725"));
  TEST_ASSERT_EQUAL(3725, parseDuration("1:02:05"));
  TEST_ASSERT_EQUAL(3725, parseDuration("62:05"));
  TEST_ASSERT_EQUAL(0, parseDuration("soon"));
  auto items = parseAll(kFeed, 4096);
  TEST_ASSERT_EQUAL(3725, items[0].durationSeconds);
  TEST_ASSERT_EQUAL(3725, items[1].durationSeconds);
}

void test_rfc822_with_offset() {
  TEST_ASSERT_EQUAL_INT64(1793687400, parseRfc822("Tue, 03 Nov 2026 07:30:00 +0100"));
  TEST_ASSERT_EQUAL_INT64(1793613600, parseRfc822("Mon, 02 Nov 2026 10:00:00 GMT"));
  TEST_ASSERT_EQUAL_INT64(1793613600, parseRfc822("2 Nov 2026 10:00:00 UT"));
  TEST_ASSERT_EQUAL_INT64(0, parseRfc822("gestern"));
}

void test_split_at_every_byte() {
  auto whole = parseAll(kFeed, 4096);
  auto bytewise = parseAll(kFeed, 1);
  TEST_ASSERT_EQUAL(whole.size(), bytewise.size());
  for (size_t i = 0; i < whole.size(); ++i) {
    TEST_ASSERT_EQUAL_STRING(whole[i].title.c_str(), bytewise[i].title.c_str());
    TEST_ASSERT_EQUAL_STRING(whole[i].enclosureUrl.c_str(), bytewise[i].enclosureUrl.c_str());
    TEST_ASSERT_EQUAL_INT64(whole[i].publishedUnix, bytewise[i].publishedUnix);
  }
}

void test_large_description_is_not_kept() {
  std::string feed = kFeed;
  std::string huge(200 * 1024, 'x');
  size_t at = feed.find("Lange");
  feed.insert(at, huge);
  std::string longTitle(5000, 'T');
  feed.replace(feed.find("Folge 1 &#8211;"), 0, longTitle);
  auto items = parseAll(feed, 512);
  TEST_ASSERT_EQUAL(2, items.size());
  for (const auto &item : items) {
    TEST_ASSERT_TRUE(item.title.size() <= 512);
  }
}

void test_long_enclosure_urls_are_kept_whole_or_skipped() {
  std::string longUrl = "https://tracker.example/" + std::string(1500, 'a') + "/ep.mp3";
  std::string tooLong = "https://tracker.example/" + std::string(3000, 'b') + "/ep.mp3";
  std::string xml = "<rss><channel><title>T</title>"
                    "<item><title>Lang</title><enclosure url=\"" + longUrl + "\" length=\"1\"/></item>"
                    "<item><title>Zu lang</title><enclosure url=\"" + tooLong + "\" length=\"1\"/></item>"
                    "</channel></rss>";
  auto items = parseAll(xml, 333);
  TEST_ASSERT_EQUAL(1, items.size());
  TEST_ASSERT_EQUAL_STRING(longUrl.c_str(), items[0].enclosureUrl.c_str());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_items_arrive_in_feed_order);
  RUN_TEST(test_cdata_and_entities_are_decoded);
  RUN_TEST(test_item_without_enclosure_is_skipped);
  RUN_TEST(test_missing_guid_uses_enclosure_url);
  RUN_TEST(test_duration_forms);
  RUN_TEST(test_rfc822_with_offset);
  RUN_TEST(test_split_at_every_byte);
  RUN_TEST(test_large_description_is_not_kept);
  RUN_TEST(test_long_enclosure_urls_are_kept_whole_or_skipped);
  return UNITY_END();
}
