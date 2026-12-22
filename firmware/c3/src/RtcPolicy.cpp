#include "RtcPolicy.h"

namespace rtcpolicy {

namespace {

std::int64_t daysFromCivil(int year, int month, int day) {
  year -= month <= 2;
  const std::int64_t era = (year >= 0 ? year : year - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(year - era * 400);
  const unsigned doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

void civilFromDays(std::int64_t z, int& year, int& month, int& day) {
  z += 719468;
  const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const std::int64_t y = static_cast<std::int64_t>(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  const unsigned d = doy - (153 * mp + 2) / 5 + 1;
  const unsigned m = mp < 10 ? mp + 3 : mp - 9;
  year = static_cast<int>(y + (m <= 2));
  month = static_cast<int>(m);
  day = static_cast<int>(d);
}

}  // namespace

std::int64_t civilToEpoch(int year, int month, int day, int hour, int minute,
                          int second) {
  const std::int64_t days = daysFromCivil(year, month, day);
  return days * 86400 + static_cast<std::int64_t>(hour) * 3600 +
         static_cast<std::int64_t>(minute) * 60 + second;
}

void epochToCivil(std::int64_t epoch, int& year, int& month, int& day,
                  int& hour, int& minute, int& second) {
  std::int64_t days = epoch / 86400;
  std::int64_t rem = epoch - days * 86400;
  if (rem < 0) {
    rem += 86400;
    days -= 1;
  }
  year = 0;
  month = 0;
  day = 0;
  civilFromDays(days, year, month, day);
  hour = static_cast<int>(rem / 3600);
  minute = static_cast<int>((rem % 3600) / 60);
  second = static_cast<int>(rem % 60);
}

bool epochPlausible(std::uint32_t epoch) {
  const std::int64_t e = static_cast<std::int64_t>(epoch);
  const std::int64_t minEpoch = civilToEpoch(kMinYear, 1, 1, 0, 0, 0);
  const std::int64_t maxEpoch = civilToEpoch(kMaxYear, 12, 31, 23, 59, 59);
  return e >= minEpoch && e <= maxEpoch;
}

}  // namespace rtcpolicy