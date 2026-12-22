#pragma once

#include <cstdint>

// Pure DS1302 (UTC epoch) policy for the C3 coprocessor. No Arduino, no RTC
// hardware in here — just validation and UTC civil/epoch conversion, so it can
// be unit-tested on the host. The C3 owns the DS1302; the CYD owns timezone.
namespace rtcpolicy {

// A sensible product year range for the DS1302. The DS1302 stores a two-digit
// year (2000..2099); accepted UTC epochs are bounded accordingly. Bounds are
// intentionally explicit and shared so validation is identical on both ends.
constexpr int kMinYear = 2025;
constexpr int kMaxYear = 2099;

// True when epoch converts to a civil date inside the accepted product range.
bool epochPlausible(std::uint32_t epoch);

// UTC civil <-> epoch conversions (public-domain algorithm by Howard Hinnant).
std::int64_t civilToEpoch(int year, int month, int day, int hour, int minute,
                          int second);
void epochToCivil(std::int64_t epoch, int& year, int& month, int& day,
                  int& hour, int& minute, int& second);

}  // namespace rtcpolicy