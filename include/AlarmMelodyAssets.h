#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace alarmmelody {
constexpr uint8_t count = 9;
constexpr uint32_t maxBytes = 44 + 22050u * 2u * 45u;
constexpr uint32_t minBytes = 44 + 22050u * 2u * 2u;
constexpr size_t chunkBytes = 1536;
// File identity for manual imports, not a cryptographic authenticity check.
inline bool matchesCatalog(uint8_t slot, uint32_t crc) {
  static const uint32_t catalog[] = {0, 0xcae86c80, 0x07f2aeba, 0x89f73be9, 0x7d6550ba, 0x997a0620};
  return slot > 0 && slot < count && (slot >= 6 || crc == catalog[slot]);
}
inline const char* path(uint8_t id) {
  static const char* const paths[count] = {
    "/clock/audio/alarm.wav",
    "/clock/audio/melodies/morning_dew.wav",
    "/clock/audio/melodies/forest_dawn.wav",
    "/clock/audio/melodies/sunrise_bells.wav",
    "/clock/audio/melodies/quiet_meadow.wav",
    "/clock/audio/melodies/gentle_stream.wav",
    "/clock/audio/melodies/custom_1.wav",
    "/clock/audio/melodies/custom_2.wav",
    "/clock/audio/melodies/custom_3.wav"
  };
  return paths[id < count ? id : 0];
}
inline uint16_t le16(const uint8_t* b) { return uint16_t(b[0]) | uint16_t(b[1]) << 8; }
inline uint32_t le32(const uint8_t* b) { return uint32_t(le16(b)) | uint32_t(le16(b+2)) << 16; }
inline bool sizeOk(uint32_t n) { return n >= minBytes && n <= maxBytes && !(n & 1); }
// Deliberately restricted canonical 44-byte PCM header for new files.
// The existing legacy WAV continues through its original parser.
inline bool headerOk(const uint8_t* h, uint32_t bytes) {
  return sizeOk(bytes) && !memcmp(h,"RIFF",4) && le32(h+4)==bytes-8 &&
    !memcmp(h+8,"WAVEfmt ",8) && le32(h+16)==16 && le16(h+20)==1 &&
    le16(h+22)==1 && le32(h+24)==22050 && le32(h+28)==44100 &&
    le16(h+32)==2 && le16(h+34)==16 && !memcmp(h+36,"data",4) &&
    le32(h+40)==bytes-44;
}
inline uint32_t crc32(uint32_t crc, const uint8_t* data, size_t n) {
  while (n--) {
    crc ^= *data++;
    for (unsigned bit=0;bit<8;++bit) crc=(crc>>1) ^ (0xedb88320u & (0u-(crc&1u)));
  }
  return crc;
}
inline bool number(const char* s, uint32_t& v, uint32_t limit) {
  v=0;
  if (!s || !*s) return false;
  while (*s) {
    if (*s<'0' || *s>'9') return false;
    const unsigned d=*s++-'0';
    if (d>limit || v>(limit-d)/10) return false;
    v=v*10+d;
  }
  return true;
}
inline int hex(char c) {
  if(c>='0'&&c<='9')return c-'0';
  if(c>='a'&&c<='f')return c-'a'+10;
  if(c>='A'&&c<='F')return c-'A'+10;
  return -1;
}
inline bool unhex(const char* s,uint8_t* data,size_t n) {
  if(!s || strlen(s)!=2*n)return false;
  for(size_t i=0;i<n;++i){
    const int a=hex(s[2*i]), b=hex(s[2*i+1]);
    if(a<0||b<0)return false;
    data[i]=uint8_t(a*16+b);
  }
  return true;
}
}
