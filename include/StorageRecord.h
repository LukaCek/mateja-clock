#pragma once
#include <cstdint>
#include <cstring>

namespace storage {
enum Group : uint8_t { Alarm = 1, Display, Date, Wifi, Ntfy, Immich, Ota };
// Little-endian, fixed-width ESP32 wire format. CRC covers length, identity,
// revision and payload. The same envelope is used for SD snapshots.
struct Header {
  uint32_t crc, revision;
  uint16_t length;
  uint8_t version, group;
};
static_assert(sizeof(Header) == 12, "wire format");

inline uint32_t checksum(const void* data, size_t length) {
  auto p = static_cast<const uint8_t*>(data);
  uint32_t crc = UINT32_MAX;
  for (size_t i = 4; i < length; ++i) {
    crc ^= p[i];
    for (int bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
  }
  return ~crc;
}

inline void seal(Header& h, uint8_t group, uint32_t revision, uint16_t length) {
  h = {0, revision, length, 2, group};
  h.crc = checksum(&h, sizeof(h) + length);
}
inline bool valid(const Header& h, uint8_t group, size_t bytes) {
  return h.version == 2 && h.group == group && h.revision &&
         bytes == sizeof(Header) + h.length && h.crc == checksum(&h, bytes);
}

inline bool validDate(int year, int month, int day) {
  constexpr int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
  return year >= 1970 && year <= 2200 && month >= 1 && month <= 12 &&
         day >= 1 && day <= days[month - 1] + (month == 2 && leap);
}
inline bool validKey(int64_t key) {
  return !key ||
         (key > 0 && key <= 220012312359LL && key % 100 < 60 &&
          key / 100 % 100 < 24 &&
          validDate(key / 100000000, key / 1000000 % 100, key / 10000 % 100));
}
}  // namespace storage
