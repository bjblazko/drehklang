#pragma once

#include "Fetcher.h"

namespace drehklang::drivers {

// podcast::Fetcher over Arduino's HTTPClient. HTTPS is verified against the
// core's built-in certificate bundle. Redirects are followed here rather
// than by HTTPClient, which keeps the first URL's client type and so
// cannot go from http to https (podcast enclosures do, through trackers).
// HTTP/1.0, so a body is never chunked and arrives as plain bytes.
class HttpFetch : public podcast::Fetcher {
 public:
  static constexpr int kMaxRedirects = 8;
  static constexpr uint32_t kTimeoutMs = 15000;

  podcast::FetchResult get(const std::string &url, const std::map<std::string, std::string> &headers,
                           const std::function<bool(const podcast::FetchResult &)> &onHeaders,
                           const std::function<bool(const uint8_t *, size_t)> &sink,
                           const std::atomic<bool> &cancel) override;
};

}  // namespace drehklang::drivers
