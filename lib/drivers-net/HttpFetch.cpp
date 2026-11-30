#include "HttpFetch.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <esp_heap_caps.h>

#include <memory>

#include "RssDates.h"
#include "UrlResolve.h"
#include "Version.h"

namespace drehklang::drivers {

namespace {

constexpr size_t kBufferBytes = 8192;
const char *kCollected[] = {"Location", "ETag", "Last-Modified", "Date"};

bool isRedirect(int status) {
  return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

std::unique_ptr<NetworkClient> clientFor(const std::string &url) {
  if (!podcast::isHttps(url)) return std::make_unique<NetworkClient>();
  auto tls = std::make_unique<NetworkClientSecure>();
  tls->useBuiltinCACertBundle();
  return tls;
}

void fillHeaders(HTTPClient &http, podcast::FetchResult &result) {
  result.contentLength = http.getSize();
  result.etag = http.header("ETag").c_str();
  result.lastModified = http.header("Last-Modified").c_str();
  result.dateUnix = podcast::parseRfc822(http.header("Date").c_str());
}

// Copies the body to `sink` until the announced length arrived, the
// server closed, `sink` refused, `cancel` was set or nothing came for
// kTimeoutMs. True when it ended because the body was over.
bool pump(HTTPClient &http, const std::function<bool(const uint8_t *, size_t)> &sink,
          const std::atomic<bool> &cancel) {
  auto *buf = static_cast<uint8_t *>(heap_caps_malloc(kBufferBytes, MALLOC_CAP_SPIRAM));
  if (buf == nullptr) return false;
  NetworkClient *stream = http.getStreamPtr();
  int64_t remaining = http.getSize();
  uint32_t lastData = millis();
  bool over = false;
  while (!cancel.load()) {
    if (remaining == 0) {
      over = true;
      break;
    }
    const size_t avail = stream->available();
    if (avail == 0) {
      if (!stream->connected()) {
        over = remaining < 0;  // Without a length, a close ends the body.
        break;
      }
      if (millis() - lastData > HttpFetch::kTimeoutMs) break;
      delay(1);
      continue;
    }
    const int n = stream->readBytes(buf, std::min(avail, kBufferBytes));
    if (n <= 0) continue;
    lastData = millis();
    if (!sink(buf, static_cast<size_t>(n))) break;
    if (remaining > 0) remaining -= n;
  }
  heap_caps_free(buf);
  return over;
}

}  // namespace

podcast::FetchResult HttpFetch::get(const std::string &url, const std::map<std::string, std::string> &headers,
                                    const std::function<bool(const podcast::FetchResult &)> &onHeaders,
                                    const std::function<bool(const uint8_t *, size_t)> &sink,
                                    const std::atomic<bool> &cancel) {
  podcast::FetchResult result;
  std::string current = url;
  for (int hop = 0; hop <= kMaxRedirects && !cancel.load(); ++hop) {
    auto client = clientFor(current);
    HTTPClient http;
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    http.useHTTP10(true);
    http.setTimeout(kTimeoutMs);
    http.setConnectTimeout(kTimeoutMs);
    http.setUserAgent(String("Drehklang/") + kVersion);
    http.collectHeaders(kCollected, sizeof(kCollected) / sizeof(kCollected[0]));
    if (!http.begin(*client, current.c_str())) return result;
    for (const auto &header : headers) http.addHeader(header.first.c_str(), header.second.c_str());
    result.status = http.GET();
    if (isRedirect(result.status) && http.hasHeader("Location")) {
      current = podcast::resolveUrl(current, http.header("Location").c_str());
      http.end();
      continue;
    }
    fillHeaders(http, result);
    const bool wanted = onHeaders(result);
    if (wanted && (result.status == 200 || result.status == 206)) {
      result.closedCleanly = pump(http, sink, cancel);
    }
    http.end();
    return result;
  }
  return result;
}

}  // namespace drehklang::drivers
