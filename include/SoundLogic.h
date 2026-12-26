#pragma once
#include "OtaLogic.h"
#include <cstdio>
#include <cstring>
namespace soundlogic {
constexpr uint32_t kMaxBytes=2U*1024U*1024U;
struct Definition { const char* id; const char* name; };
inline const Definition* definitions(size_t& count) {
  static const Definition items[]={
    {"morning_dew","Jutranja rosa"},{"forest_dawn","Gozdno jutro"},
    {"sunrise_bells","Sončni vzhod"},{"quiet_meadow","Tihi travnik"},
    {"gentle_stream","Ob potočku"}};
  count=sizeof(items)/sizeof(items[0]); return items;
}
inline const char* name(const char* id) {
  if (!id) return nullptr;
  if (!strcmp(id,"default")) return "Privzeto";
  size_t count; auto items=definitions(count);
  for(size_t i=0;i<count;++i) if(!strcmp(items[i].id,id)) return items[i].name;
  return nullptr;
}
inline bool validId(const char* id) {
  if(!id || !*id || !strcmp(id,"default") || strlen(id)>=32) return false;
  for(const char* p=id;*p;++p)
    if(!((*p>='a'&&*p<='z')||(*p>='0'&&*p<='9')||*p=='_')) return false;
  return true;
}
struct Choice {
  char id[32]{};
  char version[24]{};
};
inline bool parseFilename(const char* path, Choice& out) {
  if (!path) return false;
  const char* base=strrchr(path,'/');
  if(base) ++base; else base=path;
  const char* dash=strchr(base,'-');
  if(!dash || dash==base || size_t(dash-base)>=sizeof(out.id)) return false;
  Choice choice;
  memcpy(choice.id,base,dash-base);
  if(!validId(choice.id)) return false;
  const char* ver=dash+1; size_t len=strlen(ver);
  if(len<=4 || len-4>=sizeof(out.version) || strcmp(ver+len-4,".wav")) return false;
  memcpy(choice.version,ver,len-4);
  otalogic::SemVer parsed;
  if(!otalogic::parseSemVer(choice.version,parsed)) return false;
  out=choice;
  return true;
}
inline bool encodeSelection(const Choice& value,char* out,size_t cap) {
  otalogic::SemVer v;
  bool def=!strcmp(value.id,"default") && !value.version[0];
  if(!def && (!validId(value.id)||!otalogic::parseSemVer(value.version,v))) return false;
  int n=snprintf(out,cap,"%s %s\n",value.id,def?"-":value.version);
  return n>0&&size_t(n)<cap;
}
inline bool parseSelection(const char* record,Choice& out) {
  // Canonical record only; no trailing bytes or whitespace aliases.
  if(!record || strlen(record)>=64) return false;
  Choice candidate; char v[24],tail;
  if(sscanf(record,"%31s %23s%c",candidate.id,v,&tail)!=3 || tail!='\n') return false;
  if(strcmp(v,"-")) snprintf(candidate.version,sizeof(candidate.version),"%s",v);
  char check[64];
  if(!encodeSelection(candidate,check,sizeof(check))||strcmp(check,record)) return false;
  out=candidate; return true;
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
