#pragma once
#include "RtclinkProtocol.h"
#include <cstring>
namespace rtcdiag {
constexpr uint32_t kLeaseMs=12000,kRenewMs=4000,kSendIntervalMs=100,kUsbSessionMs=900000,kProbeLimit=8;
constexpr uint16_t kMaxLine=224;
constexpr uint8_t kChunkHeader=8,kChunkBytes=rtclink::kMaxPayload-kChunkHeader;
struct Chunk {uint32_t seq=0;uint16_t offset=0,total=0;uint8_t size=0;const uint8_t* bytes=nullptr;};
inline void put32(uint8_t* d,uint32_t v){for(unsigned i=0;i<4;i++)d[i]=uint8_t(v>>(8*i));}
inline uint32_t get32(const uint8_t* p){uint32_t v=0;for(unsigned i=0;i<4;i++)v|=uint32_t(p[i])<<(8*i);return v;}
inline void put16(uint8_t* d,uint16_t v){d[0]=uint8_t(v);d[1]=uint8_t(v>>8);}
inline uint16_t get16(const uint8_t* p){return uint16_t(p[0])|(uint16_t(p[1])<<8);}
inline bool chunkValid(const Chunk& c){return c.seq&&c.total&&c.total<=kMaxLine&&c.size&&c.size<=kChunkBytes&&c.offset<c.total&&unsigned(c.offset)+c.size<=c.total&&c.bytes;}
inline uint8_t encode(const Chunk& c,uint8_t* out,uint8_t cap){
  if(!chunkValid(c))return 0;
  uint8_t b[rtclink::kMaxPayload];put32(b,c.seq);put16(b+4,c.offset);put16(b+6,c.total);memcpy(b+8,c.bytes,c.size);return rtclink::encodeFrame(rtclink::Type::kDiagEvent,b,uint8_t(kChunkHeader+c.size),out,cap);
}
inline bool decode(const rtclink::Frame& f,Chunk& c){
  if(f.type!=rtclink::Type::kDiagEvent||f.length<=kChunkHeader||f.length>rtclink::kMaxPayload)return false;
  c.seq=get32(f.payload);c.offset=get16(f.payload+4);c.total=get16(f.payload+6);c.size=f.length-kChunkHeader;c.bytes=f.payload+8;return chunkValid(c);
}
inline uint8_t subscription(bool enable,uint8_t* out,uint8_t cap){const uint8_t v=enable?1:0;return rtclink::encodeFrame(rtclink::Type::kDiagSubscribe,&v,1,out,cap);}
inline bool decodeSubscription(const rtclink::Frame& f,bool& enable){if(f.type!=rtclink::Type::kDiagSubscribe||f.length!=1||f.payload[0]>1)return false;enable=f.payload[0]==1;return true;}
// Defense in depth: only the explicitly audited technical prefixes, printable
// ASCII and one terminal newline. Never treat a wire line as a format string.
inline bool safeLine(const char* line,uint16_t n){
  if(!line||n<2||n>kMaxLine||line[n-1]!='\n')return false;
  for(uint16_t i=0;i<n-1;++i){const unsigned char c=line[i];if(c=='\r'&&i==n-2)continue;if(c<32||c>126)return false;}
  // Additional conservative guard against future call-site mistakes. This is
  // not a general redactor: arbitrary unapproved output is never mirrored.
  constexpr const char* denied[]={"password=","token=","api-key","authorization:","ssid=","host=","path=","sender=","key=","asset=","sha256="};
  for(auto word:denied){const size_t z=strlen(word);for(size_t i=0;i+z<=n;++i){size_t j=0;for(;j<z;++j){unsigned char c=line[i+j];if(c>='A'&&c<='Z')c=uint8_t(c+32);if(c!=word[j])break;}if(j==z)return false;}}
  constexpr const char* prefixes[]={"[CYD_DIAG] ","[BOOT] ","[BETA] ","[RTC_LINK] ","[RTC_SYNC] ","[BATTERY] ","[SCREEN] ","[DISPLAY] ","[ALARM] ","[ALARM_END] ","[ALARM_AUDIO] ","[ALARM_AUDIO_MEMORY] ","[ALARM_AUDIO_WIFI] ","[PORTAL_MEDIA] ","[LOCAL_SYNC] ","[LOCAL_DELETE] ","[PHOTO_SYNC] ","[PHOTO_WORKER] ","[PHOTO_MEM] ","[NTFY] ","[NTFY_ADMISSION] ","[NTFY_OWNER_CONNECT] ","[NTFY_OWNER_HTTP] ","[NTFY_TLS_PHASE] ","[SETUP] ","[SETUP_STATUS] ","[OTA] ","[SOUND_PREVIEW] ","[BRIGHTNESS] ","[INPUT] ","[STORE] ","[TIME] ","[SD_INFO] "};
  for(auto p:prefixes){const size_t z=strlen(p);if(n>z&&!memcmp(line,p,z))return true;}return false;
}
class Lease {
 public:
  bool receive(const rtclink::Frame& f,uint32_t now){bool on;if(!decodeSubscription(f,on))return false;on_=on;at_=now;return true;}
  bool active(uint32_t now)const{return on_&&now-at_<kLeaseMs;}
  void clear(){on_=false;}
 private:bool on_=false;uint32_t at_=0;
};
// USB side: no transport requests without explicit opt-in, finite session,
// silence/probe cap for older peers or lost link, exactly one bounded line.
class Console {
 public:
  void start(uint32_t now){on_=true;support_=false;pending_=false;stop_=false;started_=now;lastRequest_=now;lastRx_=now;probes_=0;seen_=dropped_=0;used_=total_=0;seq_=0;}
  void stop(){stop_=on_&&support_;on_=false;pending_=false;used_=total_=0;}
  bool active()const{return on_;}bool supported()const{return support_;}uint32_t seen()const{return seen_;}uint32_t dropped()const{return dropped_;}
  unsigned tick(uint32_t now,bool usb,bool space){
    if(!usb){on_=pending_=stop_=false;used_=total_=0;return 0;}
    if(on_&&(now-started_>=kUsbSessionMs||(!support_&&probes_>=kProbeLimit&&now-lastRequest_>=kRenewMs)||(support_&&now-lastRx_>=kProbeLimit*kRenewMs)))stop();
    if(!space)return 0;
    if(stop_){stop_=false;return 2;}
    if(on_&&(!probes_||now-lastRequest_>=kRenewMs)){lastRequest_=now;if(probes_<kProbeLimit)++probes_;return 1;}
    return 0;
  }
  bool receive(const rtclink::Frame& f,uint32_t now){
    Chunk c;if(!on_||!decode(f,c))return false;
    if(pending_){++dropped_;return false;}
    if(!c.offset){if(used_)++dropped_;used_=0;total_=c.total;seq_=c.seq;}
    if(!total_||seq_!=c.seq||total_!=c.total||used_!=c.offset){used_=total_=0;++dropped_;return false;}
    memcpy(line_+used_,c.bytes,c.size);used_+=c.size;
    if(used_==total_){if(!safeLine(line_,used_)){used_=total_=0;++dropped_;return false;}support_=true;lastRx_=now;++seen_;pending_=true;}
    return true;
  }
  const char* line()const{return on_&&pending_?line_:nullptr;}
  uint16_t length()const{return pending_?used_:0;}
  void consumed(bool success){if(pending_&&!success)++dropped_;pending_=false;used_=total_=0;}
 private:bool on_=false,support_=false,pending_=false,stop_=false;unsigned probes_=0;uint32_t started_=0,lastRequest_=0,lastRx_=0,seen_=0,dropped_=0,seq_=0;uint16_t used_=0,total_=0;char line_[kMaxLine]{};
};
}
