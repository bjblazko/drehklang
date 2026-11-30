#include <unity.h>

#include <regex>
#include <string>

#include "FeedList.h"
#include "UrlResolve.h"

using namespace drehklang::podcast;

void setUp() {}
void tearDown() {}

void test_comments_and_blank_lines_are_ignored() {
  auto urls = parseFeedsTxt("# my feeds\n\nhttps://a.example/feed\r\n  https://b.example/rss  \n");
  TEST_ASSERT_EQUAL(2, urls.size());
  TEST_ASSERT_EQUAL_STRING("https://a.example/feed", urls[0].c_str());
  TEST_ASSERT_EQUAL_STRING("https://b.example/rss", urls[1].c_str());
}

void test_opml_outlines_with_xmlurl() {
  const char *opml =
      "<?xml version=\"1.0\"?><opml version=\"2.0\"><body>"
      "<outline text=\"Science\">"
      "  <outline type=\"rss\" text=\"Feed One\" xmlUrl=\"https://one.example/feed\"/>"
      "  <outline text=\"no feed here\"/>"
      "</outline>"
      "<outline text=\"Two\" xmlUrl='https://two.example/rss?a=1&amp;b=2'></outline>"
      "</body></opml>";
  auto urls = parseOpml(opml);
  TEST_ASSERT_EQUAL(2, urls.size());
  TEST_ASSERT_EQUAL_STRING("https://one.example/feed", urls[0].c_str());
  TEST_ASSERT_EQUAL_STRING("https://two.example/rss?a=1&b=2", urls[1].c_str());
}

void test_http_and_https_are_one_feed() {
  auto merged = mergeFeeds({{"http://A.example/f"}, {"https://a.example/f", "https://c.example/x"}});
  TEST_ASSERT_EQUAL(2, merged.size());
  TEST_ASSERT_EQUAL_STRING("http://A.example/f", merged[0].c_str());
  TEST_ASSERT_EQUAL_STRING("https://c.example/x", merged[1].c_str());
}

void test_path_case_is_kept_in_the_identity() {
  TEST_ASSERT_TRUE(normalizeFeedUrl("https://a.example/Feed") !=
                   normalizeFeedUrl("https://a.example/feed"));
}

void test_state_file_name_is_stable() {
  std::string a = stateFileName("http://A.example/f");
  std::string b = stateFileName(" https://a.example/f ");
  TEST_ASSERT_EQUAL_STRING(a.c_str(), b.c_str());
  TEST_ASSERT_TRUE(std::regex_match(a, std::regex("^/drehklang/podcasts/[0-9a-f]{8}\\.pod$")));
}

void test_redirect_locations_resolve() {
  TEST_ASSERT_EQUAL_STRING("https://cdn.example/x.mp3",
                           resolveUrl("http://a.example/p/f.mp3", "https://cdn.example/x.mp3").c_str());
  TEST_ASSERT_EQUAL_STRING("http://a.example/other?q=1",
                           resolveUrl("http://a.example/p/f.mp3?z", "/other?q=1").c_str());
  TEST_ASSERT_EQUAL_STRING("http://a.example/p/g.mp3",
                           resolveUrl("http://a.example/p/f.mp3", "g.mp3").c_str());
  TEST_ASSERT_EQUAL_STRING("https://b.example/x",
                           resolveUrl("https://a.example/f", "//b.example/x").c_str());
  TEST_ASSERT_TRUE(isHttps("HTTPS://a.example/"));
  TEST_ASSERT_FALSE(isHttps("http://a.example/"));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_comments_and_blank_lines_are_ignored);
  RUN_TEST(test_opml_outlines_with_xmlurl);
  RUN_TEST(test_http_and_https_are_one_feed);
  RUN_TEST(test_path_case_is_kept_in_the_identity);
  RUN_TEST(test_state_file_name_is_stable);
  RUN_TEST(test_redirect_locations_resolve);
  return UNITY_END();
}
