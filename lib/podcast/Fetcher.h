#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>

namespace drehklang::podcast {

struct FetchResult {
  int status = -1;  // HTTP status, or negative when no answer arrived.
  int64_t contentLength = -1;
  std::string etag, lastModified;
  int64_t dateUnix = 0;  // The server's Date header, 0 when absent.
  bool closedCleanly = false;
};

// One HTTP GET. `onHeaders` sees the final answer's status and headers
// before any body (false: do not read it); the body then goes to `sink` as
// it arrives. `sink` returning false, or `cancel` turning true, stops the
// transfer. Redirects are followed. drivers::HttpFetch is the device's;
// tests serve canned bytes.
class Fetcher {
 public:
  virtual ~Fetcher() = default;
  virtual FetchResult get(const std::string &url, const std::map<std::string, std::string> &headers,
                          const std::function<bool(const FetchResult &)> &onHeaders,
                          const std::function<bool(const uint8_t *, size_t)> &sink,
                          const std::atomic<bool> &cancel) = 0;
};

}  // namespace drehklang::podcast
