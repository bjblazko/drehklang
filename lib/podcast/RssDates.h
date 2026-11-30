#pragma once

#include <cstdint>
#include <string_view>

namespace drehklang::podcast {

// RFC 822 dates as feeds write them ("Tue, 03 Nov 2026 07:30:00 +0100",
// weekday optional, zone GMT/UT/UTC/Z, a US zone name or +-HHMM) as unix
// seconds. 0 when it does not parse.
int64_t parseRfc822(std::string_view text);

// itunes:duration: "3725", "62:05" or "1:02:05" as seconds; 0 otherwise.
uint32_t parseDuration(std::string_view text);

// Days since 1970-01-01 of a proleptic Gregorian date (month 1-12).
int64_t daysFromCivil(int64_t year, unsigned month, unsigned day);

}  // namespace drehklang::podcast
