#pragma once
#include "OtaLogic.h"
#include <cstdio>
#include <cstring>
namespace soundlogic {
constexpr uint32_t kMaxBytes=2U*1024U*1024U;
inline bool validId(const char* id) {
  if (!id) return false;
  const char* ids[]={"morning_dew","forest_dawn","sunrise_bells","quiet_meadow","gentle_stream"};
  for (auto v:ids) if (!strcmp(v,id)) return true;
  return false;
}
inline bool path(const char* id,const char* version,char* out,size_t cap) {
  otalogic::SemVer v;
  if (!validId(id)||!version||!otalogic::parseSemVer(version,v)) return false;
  int n=snprintf(out,cap,"/clock/audio/%s-%s.wav",id,version);
  return n>0&&size_t(n)<cap;
}
inline bool manifest(const otalogic::Manifest& m,const char* id) {
  char name[64]; otalogic::SemVer v;
  if (!validId(id)||strcmp(m.product,"mateja-sound")||!otalogic::parseSemVer(m.version,v)||
      m.size<46||m.size>kMaxBytes||strlen(m.sha256)!=64) return false;
  snprintf(name,sizeof(name),"sound-%s.wav",id);
  if(strcmp(name,m.firmware)) return false;
  for (auto c:m.sha256) { if(!c) break; if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false; }
  return true;
}
inline uint32_t le(const uint8_t* b){return uint32_t(b[0])|(uint32_t(b[1])<<8)|(uint32_t(b[2])<<16)|(uint32_t(b[3])<<24);}
inline bool canonicalWav(const uint8_t* b,uint32_t bytes) {
  return bytes>=46&&!(bytes&1)&&!memcmp(b,"RIFF",4)&&le(b+4)==bytes-8&&
    !memcmp(b+8,"WAVEfmt ",8)&&le(b+16)==16&&le(b+20)==0x00010001&&
    le(b+24)==22050&&le(b+28)==44100&&le(b+32)==0x00100002&&
    !memcmp(b+36,"data",4)&&le(b+40)==bytes-44;
}
}
