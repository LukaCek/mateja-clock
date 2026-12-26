#pragma once
#include "SoundLogic.h"
namespace soundlogic {
constexpr const char* kPartPath="/clock/audio/.sound.part";
enum class PublishResult { Ok, Length, Hash, Header, Exists, Rename };
enum class ExistingResult { Absent, Installed, Invalid };
// A published immutable version can be requested repeatedly without a rewrite.
// Header and exact size are checked here; no claim of a new source hash.
template<class Storage>
ExistingResult existing(Storage& sd,const otalogic::Manifest& expected,const char* dest) {
  if(!sd.exists(dest))return ExistingResult::Absent;
  uint8_t header[44]{};uint32_t actual=0;
  return sd.readHeader(dest,header,actual)&&actual==expected.size&&canonicalWav(header,actual)?
      ExistingResult::Installed:ExistingResult::Invalid;
}

// Shared production publication policy. Digest is the SHA-256 from the
// streaming network reader; the SD adapter supplies readback metadata and
// the single final rename. Never overwrite an existing version.
template<class Storage>
PublishResult publish(Storage& sd,const otalogic::Manifest& expected,
                      uint32_t received,const uint8_t digest[32],const char* dest) {
  if(received!=expected.size) return PublishResult::Length;
  static const char digits[]="0123456789abcdef";
  char hex[65]{};
  for(unsigned i=0;i<32;++i) {
    hex[2*i]=digits[digest[i]>>4];hex[2*i+1]=digits[digest[i]&15];
  }
  if(strcmp(hex,expected.sha256)) return PublishResult::Hash;
  uint8_t header[44];uint32_t actual=0;
  if(!sd.readHeader(kPartPath,header,actual)||actual!=expected.size||
      !canonicalWav(header,actual)) return PublishResult::Header;
  if(sd.exists(dest)) return PublishResult::Exists;
  if(!sd.rename(kPartPath,dest)) return PublishResult::Rename;
  return PublishResult::Ok;
}
}
