#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ringtone {
constexpr unsigned kSlots = 6;
constexpr uint32_t kMaxBytes = 2U * 1024U * 1024U;
constexpr char kDefaultPath[] = "/clock/audio/alarm.wav";
constexpr char kCatalogUrl[] =
    "https://raw.githubusercontent.com/LukaCek/mateja-clock/ringtones/ringtones/manifest.json";
constexpr char kAssetRoot[] =
    "https://raw.githubusercontent.com/LukaCek/mateja-clock/ringtones/ringtones/";

inline bool validHash(const char* hash) {
  return hash && strlen(hash) == 64 &&
      strspn(hash,"0123456789abcdef") == 64;
}
struct Entry {
  char hash[65]{};
  char name[41]{};
  uint32_t size = 0;
  bool valid() const {
    if (!memchr(hash,0,sizeof(hash)) || !memchr(name,0,sizeof(name)) ||
        !validHash(hash) || !*name || size < 44144 || size > kMaxBytes ||
        (size-44)%2) return false;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(name); *p; ++p)
      if (*p < 32 || *p == 127) return false;
    return true;
  }
};
struct Catalog {
  Entry slots[kSlots]{};
  int find(const char* hash) const {
    if (!validHash(hash)) return -1;
    for (unsigned i=0;i<kSlots;++i)
      if (slots[i].valid() && !strcmp(slots[i].hash,hash)) return i;
    return -1;
  }
  int freeSlot() const {
    for (unsigned i=0;i<kSlots;++i) if (!slots[i].valid()) return i;
    return -1;
  }
};
inline uint16_t le16(const uint8_t* b) {
  return uint16_t(b[0]) | uint16_t(b[1]) << 8;
}
inline uint32_t le32(const uint8_t* b) {
  return uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
}
// Downloaded assets must be canonical WAV. Existing original alarm.wav is
// unchanged and continues to use the established general WAV parser.
inline bool canonicalWav(const uint8_t* b, size_t length, uint32_t total) {
  return b && length >= 44 && total >= 44144 && total <= kMaxBytes &&
      !memcmp(b,"RIFF",4) && le32(b+4)==total-8 &&
      !memcmp(b+8,"WAVEfmt ",8) && le32(b+16)==16 &&
      le16(b+20)==1 && le16(b+22)==1 && le32(b+24)==22050 &&
      le32(b+28)==44100 && le16(b+32)==2 && le16(b+34)==16 &&
      !memcmp(b+36,"data",4) && le32(b+40)==total-44 && !(le32(b+40)&1);
}
} // namespace ringtone
