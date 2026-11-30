#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace drehklang::podcast {

// The podcasts the user subscribes to, read from the card: a plain URL
// list (/Podcasts/feeds.txt) and any OPML export (/Podcasts/*.opml), see
// docs/superpowers/specs/2026-11-30-podcasts-design.md. Pure text in,
// URLs out, so it is host-tested.

// A feed's identity, not a URL to fetch: trimmed, scheme and host in lower
// case, https folded into http (a feed moving to TLS stays the same feed).
std::string normalizeFeedUrl(std::string_view url);

// One URL per line; blank lines and lines starting with '#' are skipped.
std::vector<std::string> parseFeedsTxt(std::string_view text);

// Every outline's xmlUrl, in document order, entities decoded.
std::vector<std::string> parseOpml(std::string_view xml);

// All sources in order; a feed seen before (by identity) is dropped.
std::vector<std::string> mergeFeeds(const std::vector<std::vector<std::string>> &sources);

uint32_t fnv1a32(std::string_view text);

// Where a feed's state lives: "/drehklang/podcasts/<hash>.pod".
std::string stateFileName(std::string_view feedUrl);

}  // namespace drehklang::podcast
